// Реализация upload_file и publish_files (порт uv-publish/src/lib.rs).
#include "yv/publish.hpp"

#include "yv/auth.hpp"
#include "yv/cache.hpp"
#include "yv/configuration.hpp"
#include "yv/fs.hpp"
#include "yv/keyring.hpp"
#include "yv/redacted.hpp"
#include "yv/static.hpp"
#include "yv/warnings.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <sstream>

namespace yv::publish {
namespace {

/// Сгенерировать уникальную строку boundary для multipart/form-data.
std::string generate_boundary() {
    static std::atomic<std::uint64_t> counter{0};
    auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    auto n = counter.fetch_add(1, std::memory_order_relaxed);
    std::ostringstream oss;
    oss << "----yv-publish-boundary-" << std::hex << now << "-" << n;
    return oss.str();
}

/// Проверить, содержится ли подстрока без учёта регистра.
bool contains_case_insensitive(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return true;
    auto to_low = [](unsigned char c) { return static_cast<char>(std::tolower(c)); };
    std::string h(haystack);
    std::string n(needle);
    std::transform(h.begin(), h.end(), h.begin(), to_low);
    std::transform(n.begin(), n.end(), n.begin(), to_low);
    return h.find(n) != std::string::npos;
}

/// Разрешить учётные данные для публикации (trusted publishing, явные, env, keyring).
std::optional<yv::auth::Credentials> resolve_publish_credentials(
    const PublishOptions& options,
    std::optional<std::string>* out_oidc_token = nullptr) {
    // 1. Явные учётные данные пользователя имеют приоритет.
    if (options.token.has_value() && !options.token->empty()) {
        std::string user = options.username.value_or("__token__");
        return yv::auth::Credentials::basic(user, *options.token);
    }
    if (options.username.has_value() && options.password.has_value()) {
        return yv::auth::Credentials::basic(options.username, options.password);
    }

    // 2. Переменные окружения UV_PUBLISH_*.
    const char* env_tok = std::getenv("UV_PUBLISH_TOKEN");
    const char* env_user = std::getenv("UV_PUBLISH_USERNAME");
    const char* env_pass = std::getenv("UV_PUBLISH_PASSWORD");
    if (env_tok && env_tok[0] != '\0') {
        std::string user = (env_user && env_user[0] != '\0') ? std::string(env_user) : "__token__";
        return yv::auth::Credentials::basic(user, std::string(env_tok));
    }
    if (env_user && env_user[0] != '\0' && env_pass && env_pass[0] != '\0') {
        return yv::auth::Credentials::basic(std::string(env_user), std::string(env_pass));
    }

    // 3. Trusted publishing (OIDC), если разрешено режимом.
    if (options.trusted_publishing != TrustedPublishing::Never) {
        try {
            TrustedPublishingToken tp = obtain_oidc_token(options.publish_url);
            if (!tp.empty()) {
                if (out_oidc_token) *out_oidc_token = tp.value;
                return yv::auth::Credentials::basic(std::string("__token__"), tp.value);
            }
        } catch (const PublishError&) {
            if (options.trusted_publishing == TrustedPublishing::Always) {
                throw;
            }
            // В режиме Automatic молча переходим к keyring / анонимной загрузке.
        }
    }

    // 4. Keyring provider, если включён и запрошен токен/пароль.
    if (options.keyring_provider != "disabled") {
        try {
            auto provider = yv::auth::create_keyring_provider(
                yv::auth::KeyringProviderType::Auto);
            if (provider) {
                const std::string service = options.publish_url;
                auto creds = provider->get_credentials(service, options.username);
                if (creds.has_value()) {
                    return creds;
                }
            }
        } catch (...) {
        }
    }

    return std::nullopt;
}

/// Сформировать JSON-массив PEP 740 attestations (если разрешены и сгенерированы).
std::optional<std::string> build_attestations_json(
    const DistributionFile& file,
    const PublishOptions& options,
    const std::optional<std::string>& oidc_token) {
    if (options.no_attestations) return std::nullopt;

    bool allow_auto = (options.trusted_publishing != TrustedPublishing::Never);
    if (!allow_auto && options.skip_signing) return std::nullopt;

    // В тестовом режиме без реального Fulcio/Rekor signing, если skip_signing == true,
    // не пытаемся делать сетевые вызовы Sigstore.
    if (options.skip_signing) return std::nullopt;

    if (oidc_token.has_value()) {
        auto att = generate_publish_attestation(file, *oidc_token);
        if (att.has_value()) {
            nlohmann::json arr = nlohmann::json::array();
            arr.push_back(att->to_json());
            return arr.dump();
        }
    }
    return std::nullopt;
}

} // namespace

UploadResult upload_file(const DistributionFile& file, const PublishOptions& options) {
    UploadResult res;
    res.filename = file.raw_filename;

    // 1. Подготовка полей метаданных и валидация (Core Metadata 2.3/2.4).
    std::optional<std::string> oidc_token;
    auto creds = resolve_publish_credentials(options, &oidc_token);
    auto attestations_json = build_attestations_json(file, options, oidc_token);

    std::vector<std::pair<std::string, std::string>> fields;
    try {
        fields = build_upload_form_fields(file, attestations_json);
    } catch (const std::exception& ex) {
        res.status = UploadStatus::Failed;
        res.message = ex.what();
        return res;
    }

    // 2. Сборка multipart/form-data тела запроса.
    const std::string boundary = generate_boundary();
    std::string body;
    try {
        body = build_multipart_body(boundary, fields, file.path, file.raw_filename);
    } catch (const std::exception& ex) {
        res.status = UploadStatus::Failed;
        res.message = ex.what();
        return res;
    }

    // 3. Заголовки запроса, включая Basic/Bearer авторизацию.
    std::map<std::string, std::string> headers;
    headers["Content-Type"] = "multipart/form-data; boundary=" + boundary;
    headers["Accept"] = "application/json;q=0.9, text/plain;q=0.8, text/html;q=0.7";
    if (creds.has_value()) {
        if (auto hdr = creds->to_header_value()) {
            headers["Authorization"] = *hdr;
        }
    }

    // 4. Отправка POST-запроса на Warehouse Upload API.
    HttpResponse resp = http_request("POST", options.publish_url, headers, body,
                                     options.insecure_hosts);

    if (!resp.ok()) {
        res.status = UploadStatus::Failed;
        res.message = "Failed to send POST request to `" + options.publish_url +
                      "`: " + resp.error;
        return res;
    }

    res.http_status = resp.status_code;

    if (resp.is_success()) {
        res.status = UploadStatus::Uploaded;
        res.message = "Uploaded";
        return res;
    }

    const std::string err_msg = extract_error_message(resp.body, resp.status_code);

    // 409 Conflict или 400 с "already exists" -> уже существует.
    if (resp.status_code == 409 ||
        (resp.status_code == 400 && contains_case_insensitive(resp.body, "already exists")) ||
        (resp.status_code == 400 && contains_case_insensitive(err_msg, "use a different version"))) {
        res.status = UploadStatus::AlreadyExists;
        res.message = err_msg;
        return res;
    }

    res.status = UploadStatus::Failed;
    if (resp.status_code == 401) {
        res.message = "Unauthorized (status code 401). Server says: " + err_msg;
    } else if (resp.status_code == 403) {
        res.message = "Permission denied (status code 403): " + err_msg;
    } else if (resp.status_code == 405) {
        res.message =
            "POST requests are not supported by the endpoint, are you using the simple index "
            "URL instead of the upload URL? Server says: " +
            err_msg;
    } else {
        res.message = "Server returned status code " + std::to_string(resp.status_code) +
                      ". Server says: " + err_msg;
    }
    return res;
}

PublishSummary publish_files(const std::vector<std::filesystem::path>& paths,
                             const PublishOptions& options) {
    PublishSummary summary;
    summary.dry_run = options.dry_run;

    if (paths.empty()) {
        throw PublishError(PublishError::Kind::PrepareFailed,
                           "Path patterns didn't match any wheels or source distributions");
    }

    for (const auto& path : paths) {
        DistributionFile file;
        try {
            file = DistributionFile::from_path(path);
        } catch (const std::exception& ex) {
            UploadResult res;
            res.filename = path.filename().string();
            res.status = UploadStatus::Failed;
            res.message = ex.what();
            summary.failed.push_back(res.filename + ": " + ex.what());
            summary.results.push_back(std::move(res));
            continue;
        }

        // Режим --dry-run: валидируем метаданные без сетевой отправки.
        if (options.dry_run) {
            try {
                auto fields = build_upload_form_fields(file, std::nullopt);
                UploadResult res;
                res.filename = file.raw_filename;
                res.status = UploadStatus::Uploaded;
                res.message = "Validated metadata (" + std::to_string(fields.size()) +
                              " form fields); dry run, skipping upload";
                summary.results.push_back(std::move(res));
            } catch (const std::exception& ex) {
                UploadResult res;
                res.filename = file.raw_filename;
                res.status = UploadStatus::Failed;
                res.message = ex.what();
                summary.failed.push_back(file.raw_filename + ": " + ex.what());
                summary.results.push_back(std::move(res));
            }
            continue;
        }

        // Проверка check-url (PEP 503/691), если указан.
        if (options.check_url.has_value() && !options.check_url->empty()) {
            try {
                auto check = check_file_exists(file, *options.check_url);
                if (check.status == CheckExistingStatus::IdenticalExists) {
                    UploadResult res;
                    res.filename = file.raw_filename;
                    res.status = UploadStatus::AlreadyExists;
                    res.message = "File already exists on index with matching hash; skipping";
                    res.skipped = true;
                    summary.skipped.push_back(file.raw_filename);
                    summary.results.push_back(std::move(res));
                    continue;
                }
                if (check.status == CheckExistingStatus::HashMismatch) {
                    UploadResult res;
                    res.filename = file.raw_filename;
                    res.status = UploadStatus::Failed;
                    res.message = check.message;
                    summary.failed.push_back(file.raw_filename + ": " + check.message);
                    summary.results.push_back(std::move(res));
                    continue;
                }
            } catch (const std::exception& ex) {
                UploadResult res;
                res.filename = file.raw_filename;
                res.status = UploadStatus::Failed;
                res.message = std::string("Failed to query check URL: ") + ex.what();
                summary.failed.push_back(file.raw_filename + ": " + res.message);
                summary.results.push_back(std::move(res));
                continue;
            }
        }

        // Загрузка файла.
        UploadResult res = upload_file(file, options);
        if (res.status == UploadStatus::Uploaded) {
            summary.uploaded.push_back(file.raw_filename);
        } else if (res.status == UploadStatus::AlreadyExists) {
            if (options.skip_existing) {
                res.skipped = true;
                summary.skipped.push_back(file.raw_filename);
            } else {
                res.status = UploadStatus::Failed;
                res.message = "File already exists: " + res.message;
                summary.failed.push_back(file.raw_filename + ": " + res.message);
            }
        } else {
            summary.failed.push_back(file.raw_filename + ": " + res.message);
        }
        summary.results.push_back(std::move(res));
    }

    return summary;
}

} // namespace yv::publish
