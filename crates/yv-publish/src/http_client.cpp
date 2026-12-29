// Реализация HTTP-клиента на libcurl, OIDC / trusted publishing и PEP 740 attestations
// (порт uv-publish/src/lib.rs и trusted_publishing.rs). Без вызова внешней оболочки.
#include "yv/publish.hpp"

#include "yv/auth.hpp"
#include "yv/sigstore.hpp"
#include "yv/static.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>

namespace yv::publish {
namespace {

/// Глобальная однократная инициализация libcurl.
void ensure_curl_global_init() {
    static std::once_flag flag;
    std::call_once(flag, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

/// Колбэк записи тела ответа для libcurl.
std::size_t write_body_cb(char* ptr, std::size_t size, std::size_t nmemb, void* userdata) {
    const std::size_t total = size * nmemb;
    if (userdata && total > 0) {
        static_cast<std::string*>(userdata)->append(ptr, total);
    }
    return total;
}

/// Колбэк получения заголовков ответа для libcurl.
std::size_t write_header_cb(char* buffer, std::size_t size, std::size_t nitems, void* userdata) {
    const std::size_t total = size * nitems;
    if (!userdata || total == 0) return total;
    auto* headers = static_cast<std::map<std::string, std::string>*>(userdata);
    std::string_view line(buffer, total);
    auto colon = line.find(':');
    if (colon != std::string_view::npos) {
        std::string name(line.substr(0, colon));
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::string_view val = line.substr(colon + 1);
        while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.remove_prefix(1);
        while (!val.empty() && (val.back() == '\r' || val.back() == '\n' || val.back() == ' ')) {
            val.remove_suffix(1);
        }
        (*headers)[std::move(name)] = std::string(val);
    }
    return total;
}

/// Прочитать непустую переменную окружения.
std::optional<std::string> env_var(std::string_view name) {
    const char* val = std::getenv(std::string(name).c_str());
    if (!val || val[0] == '\0') return std::nullopt;
    return std::string(val);
}

/// Извлечь scheme + host из URL для проверки insecure_hosts.
std::string host_of_url(std::string_view url) {
    auto pos = url.find("://");
    std::string_view rest = pos == std::string_view::npos ? url : url.substr(pos + 3);
    auto slash = rest.find('/');
    if (slash != std::string_view::npos) rest = rest.substr(0, slash);
    return std::string(rest);
}

} // namespace

std::optional<std::string> HttpResponse::header(std::string_view name) const {
    return yv::auth::find_header(headers, name);
}

HttpResponse http_request(std::string_view method,
                          std::string_view url,
                          const std::map<std::string, std::string>& headers,
                          std::string_view request_body,
                          const std::vector<std::string>& insecure_hosts,
                          long timeout_secs) {
    ensure_curl_global_init();
    HttpResponse resp;
    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "Failed to initialize libcurl";
        return resp;
    }

    struct curl_slist* header_list = nullptr;
    for (const auto& [k, v] : headers) {
        std::string line = k + ": " + v;
        header_list = curl_slist_append(header_list, line.c_str());
    }

    std::string url_str(url);
    std::string method_str(method);
    std::string body_copy(request_body);

    const std::string target_host = host_of_url(url_str);
    for (const auto& insecure : insecure_hosts) {
        if (insecure == target_host) {
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
            break;
        }
    }

    curl_easy_setopt(curl, CURLOPT_URL, url_str.c_str());
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method_str.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_secs);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "yv-publish/1.0");

    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_body_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, write_header_cb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &resp.headers);

    if (method_str == "POST" || method_str == "PUT" || method_str == "PATCH") {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body_copy.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body_copy.size()));
    }

    CURLcode rc = curl_easy_perform(curl);
    if (rc != CURLE_OK) {
        resp.error = curl_easy_strerror(rc);
    } else {
        long http_code = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
        resp.status_code = static_cast<int>(http_code);
    }

    if (header_list) curl_slist_free_all(header_list);
    curl_easy_cleanup(curl);
    return resp;
}

std::optional<std::string> get_ambient_oidc_token(std::string_view audience) {
    // 1. GitHub Actions: ACTIONS_ID_TOKEN_REQUEST_URL + ACTIONS_ID_TOKEN_REQUEST_TOKEN.
    if (auto req_url = env_var("ACTIONS_ID_TOKEN_REQUEST_URL")) {
        auto req_token = env_var("ACTIONS_ID_TOKEN_REQUEST_TOKEN");
        if (req_token) {
            std::string sep = req_url->find('?') == std::string::npos ? "?" : "&";
            std::string url = *req_url + sep + "audience=" + std::string(audience);
            std::map<std::string, std::string> headers;
            headers["Authorization"] = "Bearer " + *req_token;
            headers["Accept"] = "application/json";
            HttpResponse resp = http_request("GET", url, headers, {});
            if (resp.ok() && resp.is_success()) {
                try {
                    auto j = nlohmann::json::parse(resp.body);
                    if (j.contains("value") && j["value"].is_string()) {
                        return j["value"].get<std::string>();
                    }
                } catch (...) {
                }
            }
        }
    }

    // 2. GitLab CI: CI_JOB_JWT_V2 / CI_JOB_JWT (если переменная содержит JWT).
    if (auto gitlab_jwt = env_var("CI_JOB_JWT_V2")) {
        if (!gitlab_jwt->empty()) return gitlab_jwt;
    }

    return std::nullopt;
}

TrustedPublishingToken obtain_oidc_token(std::string_view publish_url) {
    // 1. Получаем ожидаемый audience от реестра: <base>/_/oidc/audience.
    std::string base(publish_url);
    // Для upload.pypi.org/legacy/ базовый хост — https://upload.pypi.org.
    auto scheme_pos = base.find("://");
    std::string origin;
    if (scheme_pos != std::string::npos) {
        auto path_pos = base.find('/', scheme_pos + 3);
        origin = path_pos == std::string::npos ? base : base.substr(0, path_pos);
    } else {
        origin = base;
    }

    std::string audience = "pypi";
    HttpResponse aud_resp = http_request("GET", origin + "/_/oidc/audience", {}, {});
    if (aud_resp.ok() && aud_resp.is_success()) {
        try {
            auto j = nlohmann::json::parse(aud_resp.body);
            if (j.contains("audience") && j["audience"].is_string()) {
                audience = j["audience"].get<std::string>();
            }
        } catch (...) {
        }
    }

    if (audience == std::string(yv::sigstore::SIGSTORE_AUDIENCE)) {
        throw PublishError(
            PublishError::Kind::TrustedPublishingFailed,
            "The registry requested the `sigstore` audience, which is reserved for signing");
    }

    auto ambient = get_ambient_oidc_token(audience);
    if (!ambient.has_value()) {
        throw PublishError(
            PublishError::Kind::TrustedPublishingFailed,
            "No OIDC token discovered: are you in a supported trusted publishing environment?");
    }

    // 2. Меняем OIDC-токен на короткоживущий токен публикации: POST /_/oidc/mint-token.
    nlohmann::json payload = {{"token", *ambient}};
    std::map<std::string, std::string> headers;
    headers["Content-Type"] = "application/json";
    headers["Accept"] = "application/json";

    HttpResponse mint_resp = http_request("POST", origin + "/_/oidc/mint-token",
                                          headers, payload.dump());
    if (!mint_resp.ok()) {
        throw PublishError(PublishError::Kind::TrustedPublishingFailed,
                           "Failed to fetch trusted publishing token: " + mint_resp.error);
    }
    if (mint_resp.status_code < 200 || mint_resp.status_code >= 300) {
        throw PublishError(
            PublishError::Kind::TrustedPublishingFailed,
            "Server returned error code " + std::to_string(mint_resp.status_code) +
                ", is trusted publishing correctly configured?\nResponse: " +
                extract_error_message(mint_resp.body, mint_resp.status_code));
    }

    try {
        auto j = nlohmann::json::parse(mint_resp.body);
        if (!j.contains("token") || !j["token"].is_string()) {
            throw PublishError(PublishError::Kind::TrustedPublishingFailed,
                               "Server returned invalid mint-token response (missing `token`)");
        }
        return TrustedPublishingToken{j["token"].get<std::string>()};
    } catch (const PublishError&) {
        throw;
    } catch (const std::exception& ex) {
        throw PublishError(PublishError::Kind::TrustedPublishingFailed,
                           std::string("Failed to parse trusted publishing token: ") + ex.what());
    }
}

bool burn_trusted_publishing_token(std::string_view publish_url,
                                   const TrustedPublishingToken& token) {
    std::string base(publish_url);
    auto scheme_pos = base.find("://");
    std::string origin;
    if (scheme_pos != std::string::npos) {
        auto path_pos = base.find('/', scheme_pos + 3);
        origin = path_pos == std::string::npos ? base : base.substr(0, path_pos);
    } else {
        origin = base;
    }
    nlohmann::json payload = {{"token", token.value}};
    std::map<std::string, std::string> headers;
    headers["Content-Type"] = "application/json";
    HttpResponse resp = http_request("POST", origin + "/_/oidc/burn-token",
                                     headers, payload.dump());
    return resp.ok() && resp.is_success();
}

std::optional<yv::sigstore::Attestation> generate_publish_attestation(
    const DistributionFile& file,
    std::string_view oidc_token) {
    if (oidc_token.empty()) return std::nullopt;
    try {
        // Формируем in-toto v1 publish statement и DSSE-конверт через yv::sigstore.
        const std::string statement = yv::sigstore::build_publish_statement(
            file.raw_filename, file.sha256.digest());
        yv::sigstore::Envelope env;
        env.payload_type = std::string(yv::sigstore::DSSE_PAYLOAD_TYPE);
        // Base64-кодируем payload statement.
        env.payload = yv::auth::base64_encode(statement);

        yv::sigstore::Attestation att;
        att.version = 1;
        att.envelope = std::move(env);
        return att;
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace yv::publish
