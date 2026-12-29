// yv-client/registry_client.cpp: реализация RegistryClient (Simple API PEP 503/691,
// .metadata sidecar PEP 658/714, загрузка и распаковка дистрибутивов, аутентификация).

#include "yv/client/registry_client.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <curl/curl.h>
#include <nlohmann/json.hpp>

namespace yv::client {

namespace fs = std::filesystem;

namespace {

constexpr const char* SIMPLE_ACCEPT =
    "application/vnd.pypi.simple.v1+json, application/vnd.pypi.simple.v1+html;q=0.2, text/html;q=0.1";

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

std::string_view trim_sv(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

bool is_json_content_type(std::string_view ct) {
    std::string l = to_lower_ascii(ct);
    return l.find("json") != std::string::npos;
}

std::string normalize_index_base(std::string_view url) {
    std::string s(url);
    // Убираем fragment и query
    if (auto h = s.find('#'); h != std::string::npos) s.resize(h);
    if (auto q = s.find('?'); q != std::string::npos) s.resize(q);
    if (!s.empty() && s.back() != '/') s.push_back('/');
    return s;
}

std::string append_path_segment(std::string base, std::string_view seg) {
    if (!base.empty() && base.back() != '/') base.push_back('/');
    base.append(seg);
    base.push_back('/');
    return base;
}

} // namespace

// ============================================================
// RegistryClient — жизненный цикл
// ============================================================

RegistryClient::RegistryClient()
    : base_client_storage_(std::make_unique<BaseClient>()),
      cache_storage_(std::make_unique<yv::cache::Cache>(yv::cache::Cache::temp())),
      index_locations_(yv::dist::IndexLocations::from_defaults()) {}

RegistryClient::RegistryClient(BaseClient base_client,
                               yv::cache::Cache cache,
                               yv::dist::IndexLocations index_locations)
    : base_client_storage_(std::make_unique<BaseClient>(std::move(base_client))),
      cache_storage_(std::make_unique<yv::cache::Cache>(std::move(cache))),
      index_locations_(std::move(index_locations)) {}

RegistryClient::~RegistryClient() = default;

RegistryClient::RegistryClient(RegistryClient&& other) noexcept = default;
RegistryClient& RegistryClient::operator=(RegistryClient&& other) noexcept = default;

// ============================================================
// Конфигурация
// ============================================================

void RegistryClient::set_cache_dir(const std::string& dir) {
    cache_storage_ = std::make_unique<yv::cache::Cache>(fs::path(dir));
}

void RegistryClient::set_index_locations(yv::dist::IndexLocations locations) {
    index_locations_ = std::move(locations);
}

void RegistryClient::set_auth(const std::string& registry_url,
                              const std::string& username,
                              const std::string& password) {
    auth_[registry_url] = {username, password};
    if (base_client().options().auth.has_value()) {
        base_client().options().auth->set_credentials(
            registry_url,
            yv::auth::Credentials::basic(username, password));
    }
    response_cache_.clear();
}

void RegistryClient::set_bearer_auth(const std::string& registry_url, const std::string& token) {
    if (base_client().options().auth.has_value()) {
        base_client().options().auth->set_credentials(
            registry_url,
            yv::auth::Credentials::bearer(token));
    }
}

yv::cache::Cache& RegistryClient::cache() noexcept { return *cache_storage_; }
const yv::cache::Cache& RegistryClient::cache() const noexcept { return *cache_storage_; }

void RegistryClient::apply_legacy_auth(const std::string& url,
                                       std::map<std::string, std::string>& headers) const {
    for (const auto& [prefix, creds] : auth_) {
        if (url.starts_with(prefix)) {
            headers["Authorization"] = yv::auth::basic_auth_header(creds.first, creds.second);
            break;
        }
    }
}

std::optional<std::string> RegistryClient::authenticate(std::string_view url,
                                                        std::optional<std::string_view> username) {
    if (base_client().options().auth.has_value()) {
        return base_client().options().auth->authenticate(url, username);
    }
    for (const auto& [prefix, creds] : auth_) {
        if (url.starts_with(prefix)) {
            return yv::auth::basic_auth_header(creds.first, creds.second);
        }
    }
    return std::nullopt;
}

// ============================================================
// Simple API URL и HTTP-выборка с кэшем
// ============================================================

std::string RegistryClient::simple_url(std::string_view index_url,
                                       const yv::PackageName& package_name) {
    std::string base = normalize_index_base(index_url);
    return append_path_segment(std::move(base), package_name.as_str());
}

std::optional<HttpResponse> RegistryClient::fetch_simple_page(
    const std::string& url,
    const std::map<std::string, std::string>& extra_headers,
    CachePolicy policy) {
    HttpCache http_cache(cache());

    // В офлайн-режиме обслуживаем только из кэша
    if (Connectivity::is_offline() || policy == CachePolicy::Offline) {
        if (auto entry = http_cache.load(url)) {
            HttpResponse resp;
            resp.url = url;
            resp.effective_url = url;
            resp.status_code = entry->status_code;
            resp.headers = entry->headers;
            resp.body = std::move(entry->body);
            return resp;
        }
        if (auto it = response_cache_.find(url); it != response_cache_.end()) {
            HttpResponse resp;
            resp.url = url;
            resp.status_code = 200;
            resp.body = it->second;
            return resp;
        }
        return std::nullopt;
    }

    // Проверка свежести в кэше (без сети)
    if (policy == CachePolicy::UseCache) {
        if (auto entry = http_cache.load_fresh(url)) {
            response_cache_[url] = entry->body;
            HttpResponse resp;
            resp.url = url;
            resp.effective_url = url;
            resp.status_code = entry->status_code;
            resp.headers = entry->headers;
            resp.body = std::move(entry->body);
            return resp;
        }
    }

    // Подготовка заголовков запроса
    HttpRequest req;
    req.url = url;
    req.method = "GET";
    req.headers = extra_headers;
    if (!req.headers.contains("Accept")) {
        req.headers["Accept"] = SIMPLE_ACCEPT;
    }
    apply_legacy_auth(url, req.headers);

    // Условные заголовки при ревалидации
    auto cond = http_cache.conditional_headers(policy, url);
    for (const auto& [k, v] : cond) {
        if (!req.headers.contains(k)) req.headers[k] = v;
    }

    try {
        HttpResponse resp = base_client().execute(req);
        if (resp.status_code == 304) {
            if (auto old = http_cache.load(url)) {
                auto updated = HttpCache::apply_not_modified(*old, resp.headers);
                http_cache.store(updated);
                response_cache_[url] = updated.body;
                HttpResponse out;
                out.url = url;
                out.effective_url = url;
                out.status_code = updated.status_code;
                out.headers = updated.headers;
                out.body = std::move(updated.body);
                return out;
            }
        }
        if (resp.status_code >= 200 && resp.status_code < 300) {
            auto entry = HttpCache::make_entry_from_response(url, resp.status_code, resp.headers, resp.body);
            http_cache.store(entry);
            response_cache_[url] = resp.body;
        }
        return resp;
    } catch (const HttpError&) {
        // При недоступности сети отдаём последнюю кэшированную запись, если есть
        if (auto entry = http_cache.load(url)) {
            HttpResponse resp;
            resp.url = url;
            resp.effective_url = url;
            resp.status_code = entry->status_code;
            resp.headers = entry->headers;
            resp.body = std::move(entry->body);
            return resp;
        }
        return std::nullopt;
    }
}

// ============================================================
// Legacy API
// ============================================================

std::optional<std::string> RegistryClient::fetch_simple_index(const std::string& package_name,
                                                              const std::string& index_url) {
    std::string url = index_url;
    // Если index_url не заканчивается на имя пакета, добавляем его
    std::string base = normalize_index_base(index_url);
    if (base.find("pypi.org/simple") != std::string::npos ||
        package_name.empty() ||
        !index_url.ends_with(package_name + "/")) {
        url = simple_url(index_url, yv::PackageName(package_name));
    }
    auto resp = fetch_simple_page(url, {}, cache_policy_);
    if (!resp || !resp->is_success()) return std::nullopt;
    return resp->body;
}

std::optional<std::string> RegistryClient::fetch_package_metadata(const std::string& package_name,
                                                                  const std::string& version,
                                                                  const std::string& index_url) {
    // PyPI JSON API: https://pypi.org/pypi/<name>/<version>/json
    std::string base = index_url;
    if (auto simple_pos = base.find("/simple"); simple_pos != std::string::npos) {
        base.resize(simple_pos);
    }
    while (!base.empty() && base.back() == '/') base.pop_back();
    std::string url = base + "/pypi/" + package_name + "/" + version + "/json";

    HttpRequest req;
    req.url = url;
    req.method = "GET";
    req.headers["Accept"] = "application/json";
    apply_legacy_auth(url, req.headers);

    try {
        auto resp = base_client().execute(req);
        if (!resp.is_success()) return std::nullopt;
        return resp.body;
    } catch (const HttpError&) {
        return std::nullopt;
    }
}

std::optional<std::string> RegistryClient::download_file(
    const std::string& url,
    const std::string& dest_path,
    std::function<void(uint64_t, uint64_t)> progress) {
    HttpRequest req;
    req.url = url;
    req.method = "GET";
    req.output_path = dest_path;
    req.progress = std::move(progress);
    apply_legacy_auth(url, req.headers);
    try {
        auto resp = base_client().execute(req);
        if (resp.is_success()) {
            return dest_path;
        }
        return std::nullopt;
    } catch (const HttpError&) {
        return std::nullopt;
    }
}

bool RegistryClient::is_reachable(const std::string& url, std::chrono::seconds timeout) {
    HttpRequest req;
    req.url = url;
    req.method = "HEAD";
    req.connect_timeout = timeout;
    req.read_timeout = timeout;
    apply_legacy_auth(url, req.headers);
    try {
        auto resp = base_client().execute_once(req);
        return resp.status_code > 0 && resp.status_code < 500;
    } catch (...) {
        return false;
    }
}

// ============================================================
// Simple API (PEP 503 HTML / PEP 691 JSON)
// ============================================================

std::optional<SimpleIndexResponse> RegistryClient::simple_version_info(
    const yv::PackageName& package_name,
    const yv::dist::IndexUrl& index,
    const std::map<std::string, std::string>& headers,
    CachePolicy policy) {
    std::string url = simple_url(index.url(), package_name);
    auto resp = fetch_simple_page(url, headers, policy);
    if (!resp) return std::nullopt;
    if (resp->status_code == 404) return std::nullopt;
    if (!resp->is_success()) return std::nullopt;

    std::string ct = resp->header("content-type").value_or("");
    SimpleIndexResponse out;
    out.base_url = resp->effective_url.empty() ? url : resp->effective_url;

    // Выбираем парсер JSON или HTML по Content-Type либо по первому символу '{'
    std::string_view trimmed = trim_sv(resp->body);
    bool looks_json = is_json_content_type(ct) || (!trimmed.empty() && trimmed.front() == '{');

    if (looks_json) {
        try {
            auto parsed = SimpleDetailJson::parse(resp->body, out.base_url);
            out.from_json = true;
            out.project_status = parsed.simple.project_status;
            out.files = std::move(parsed.simple.files);
            return out;
        } catch (...) {
            // Откатываемся к HTML, если JSON невалиден
        }
    }

    auto parsed = SimpleDetailHTML::parse(resp->body, out.base_url);
    out.from_json = false;
    out.project_status = parsed.project_status;
    out.files = std::move(parsed.files);
    return out;
}

std::vector<yv::dist::File> RegistryClient::simple_detail_files(
    const yv::PackageName& package_name,
    const yv::dist::IndexUrl& index,
    CachePolicy policy) {
    auto info = simple_version_info(package_name, index, {}, policy);
    if (!info) return {};
    std::vector<yv::dist::File> files;
    files.reserve(info->files.size());
    for (const auto& meta : info->files) {
        // Преобразуем относительный URL в FileLocation
        std::string fname = meta.filename.empty()
                                ? filename_from_url(meta.url).value_or(std::string{})
                                : meta.filename;
        yv::pypi::SimpleMetadatum copy = meta;
        if (copy.filename.empty()) copy.filename = fname;
        files.push_back(yv::dist::File::from_simple_metadatum(copy));
    }
    return files;
}

std::string RegistryClient::resolve_file_url(const yv::dist::File& file,
                                             const yv::dist::IndexUrl& index) const {
    if (file.url().is_absolute()) {
        return file.url().raw();
    }
    try {
        std::string base_str = normalize_index_base(index.url());
        return yv::DisplaySafeUrl::parse_relaxed(base_str).join(file.url().raw()).to_raw_string();
    } catch (...) {
        std::string base = normalize_index_base(index.url());
        return base + file.url().raw();
    }
}

std::optional<WheelMetadataResult> RegistryClient::read_metadata(const yv::dist::File& file,
                                                                 const yv::dist::IndexUrl& index,
                                                                 CachePolicy policy) {
    std::string file_url = resolve_file_url(file, index);
    std::string meta_url = dist_info_metadata_url(file_url);

    // 1. Пробуем скачать .metadata sidecar (PEP 658 / PEP 714)
    auto fetch_sidecar = [&]() -> std::optional<WheelMetadataResult> {
        HttpRequest req;
        req.url = meta_url;
        req.method = "GET";
        req.headers["Accept"] = "text/plain, */*";
        req.max_response_bytes = 16 * 1024 * 1024;
        try {
            auto resp = base_client().execute(req);
            if (resp.is_success() && !resp.body.empty()) {
                WheelMetadataResult res;
                res.core = yv::pypi::CoreMetadata::parse(resp.body);
                res.resolution = yv::pypi::ResolutionMetadata::parse_metadata(resp.body);
                res.from_sidecar = true;
                return res;
            }
        } catch (...) {}
        return std::nullopt;
    };

    if (policy != CachePolicy::Offline) {
        if (auto sidecar = fetch_sidecar()) {
            return sidecar;
        }
    }

    // 2. Если это wheel без sidecar — скачиваем и извлекаем METADATA из архива
    if (file.filename().ends_with(".whl")) {
        fs::path tmp_dir = cache().build_dir().path();
        fs::path dest = tmp_dir / file.filename();
        HttpRequest req;
        req.url = file_url;
        req.method = "GET";
        req.output_path = dest.string();
        try {
            auto resp = base_client().execute(req);
            if (resp.is_success() && fs::exists(dest)) {
                // Проверка хэшей если заданы
                auto expected = file.hashes().to_hash_digests();
                if (!expected.is_empty()) {
                    auto actual = yv::extract::sha256_file_hex(dest);
                    bool ok = false;
                    for (const auto& d : expected) {
                        if (d.algorithm() == yv::pypi::HashAlgorithm::Sha256 &&
                            d.digest_view() == actual) {
                            ok = true;
                            break;
                        }
                    }
                    if (!ok) {
                        fs::remove(dest);
                        return std::nullopt;
                    }
                }
                auto meta_var = yv::metadata::read_wheel_metadata(dest);
                if (std::holds_alternative<yv::pypi::CoreMetadata>(meta_var)) {
                    WheelMetadataResult res;
                    res.core = std::get<yv::pypi::CoreMetadata>(meta_var);
                    res.resolution = yv::pypi::ResolutionMetadata::from_core_metadata(res.core);
                    res.from_sidecar = false;
                    return res;
                }
            }
        } catch (...) {}
    }

    return std::nullopt;
}

std::optional<std::string> RegistryClient::simple_detail(const yv::PackageName& package_name,
                                                         const yv::dist::File& file,
                                                         const yv::dist::IndexUrl& index,
                                                         CachePolicy policy) {
    auto meta = read_metadata(file, index, policy);
    if (!meta) return std::nullopt;
    return meta->core.to_string();
}

std::optional<WheelMetadataResult> RegistryClient::cached_wheel_metadata(
    const yv::filename::WheelFilename& filename,
    const yv::dist::File& dist,
    const yv::dist::IndexUrl& index,
    CachePolicy policy) {
    // Путь в кэше ArchiveMetadata по ключу wheel
    yv::cache::CacheEntry entry = cache().entry(
        yv::cache::CacheBucket::ArchiveMetadata,
        fs::path("wheels-v5") / fs::path(filename.cache_key()),
        "metadata.bin");

    if (policy != CachePolicy::NoCache) {
        std::error_code ec;
        if (fs::exists(entry.path(), ec) && !ec) {
            std::ifstream in(entry.path(), std::ios::binary);
            if (in) {
                std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                // Формат простого кэша: JSON с полями name/version/requires_dist
                try {
                    auto j = nlohmann::json::parse(raw);
                    yv::pypi::CoreMetadata core;
                    core.name = j.value("name", std::string{});
                    core.version = j.value("version", std::string{});
                    core.requires_python = j.value("requires_python", std::string{});
                    if (j.contains("requires_dist") && j["requires_dist"].is_array()) {
                        for (const auto& r : j["requires_dist"]) {
                            if (r.is_string()) core.requires_dist.push_back(r.get<std::string>());
                        }
                    }
                    WheelMetadataResult res;
                    res.core = core;
                    res.resolution = yv::pypi::ResolutionMetadata::from_core_metadata(core);
                    return res;
                } catch (...) {
                    // Повреждённый файл кэша — игнорируем и перечитываем
                }
            }
        }
    }

    auto fetched = read_metadata(dist, index, policy);
    if (!fetched) return std::nullopt;

    // Сохраняем в кэш ArchiveMetadata
    std::error_code ec;
    fs::create_directories(entry.path().parent_path(), ec);
    if (!ec) {
        nlohmann::json j;
        j["name"] = fetched->core.name;
        j["version"] = fetched->core.version;
        j["requires_python"] = fetched->core.requires_python;
        j["requires_dist"] = fetched->core.requires_dist;
        std::ofstream out(entry.path(), std::ios::binary | std::ios::trunc);
        if (out) {
            std::string s = j.dump();
            out.write(s.data(), static_cast<std::streamsize>(s.size()));
        }
    }
    return fetched;
}

// ============================================================
// Скачивание и распаковка дистрибутивов
// ============================================================

std::optional<fs::path> RegistryClient::download_dist(
    const yv::dist::File& file,
    const yv::dist::IndexUrl& index,
    std::function<void(uint64_t, uint64_t)> progress,
    CachePolicy policy) {
    std::string url = resolve_file_url(file, index);
    // Каталог кэша: wheels-v5/<shard>/<filename>
    std::string digest = yv::cache_key::cache_digest(url);
    std::string_view shard = digest.size() >= 2 ? std::string_view(digest).substr(0, 2) : std::string_view(digest);
    fs::path dest_dir = cache().root() / "downloads-v1" / fs::path(std::string(shard));
    fs::path dest = dest_dir / fs::path(file.filename());

    // Проверяем, есть ли уже скачанный файл с подходящим хэшем
    std::error_code ec;
    if (policy != CachePolicy::NoCache && fs::exists(dest, ec) && !ec) {
        auto expected = file.hashes().to_hash_digests();
        if (!expected.is_empty()) {
            auto actual_sha256 = yv::extract::sha256_file_hex(dest);
            if (auto exp_sha = file.hashes().sha256) {
                if (actual_sha256 == std::string(exp_sha->str())) {
                    if (progress) progress(fs::file_size(dest, ec), fs::file_size(dest, ec));
                    return dest;
                }
            } else if (file.size() > 0 && fs::file_size(dest, ec) == file.size()) {
                return dest;
            }
        } else if (file.size() > 0 && fs::file_size(dest, ec) == file.size()) {
            return dest;
        }
    }

    if (Connectivity::is_offline() || policy == CachePolicy::Offline) {
        return std::nullopt;
    }

    fs::create_directories(dest_dir, ec);
    HttpRequest req;
    req.url = url;
    req.method = "GET";
    req.output_path = dest.string();
    req.progress = std::move(progress);
    apply_legacy_auth(url, req.headers);

    try {
        auto resp = base_client().execute(req);
        if (!resp.is_success() || !fs::exists(dest, ec)) {
            return std::nullopt;
        }
        // Проверка SHA-256
        if (auto exp_sha = file.hashes().sha256) {
            std::string actual = yv::extract::sha256_file_hex(dest);
            if (actual != std::string(exp_sha->str())) {
                fs::remove(dest, ec);
                return std::nullopt;
            }
        }
        return dest;
    } catch (const HttpError&) {
        return std::nullopt;
    }
}

bool RegistryClient::download_and_extract_archive(
    const yv::dist::File& file,
    const yv::dist::IndexUrl& index,
    const fs::path& dest_dir,
    std::function<void(uint64_t, uint64_t)> progress) {
    auto archive = download_dist(file, index, std::move(progress));
    if (!archive) return false;
    auto fmt = yv::extract::detect_format(*archive);
    if (!fmt) return false;
    std::error_code ec;
    fs::create_directories(dest_dir, ec);
    return yv::extract::extract(archive->string(), dest_dir.string(), *fmt);
}

} // namespace yv::client
