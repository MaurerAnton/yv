// yv-client/cached_client.cpp: реализация CachedClient и PypiClient.

#include "yv/client/cached_client.hpp"

#include "yv/cache_key.hpp"
#include "yv/platform_tags.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>

namespace yv::client {

namespace fs = std::filesystem;

namespace {

std::string normalize_index_base(std::string_view url) {
    std::string s(url);
    if (!s.empty() && s.back() != '/') s.push_back('/');
    return s;
}

std::string normalize_pypi_name(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '_' || c == '.') out.push_back('-');
        else out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

} // namespace

// ============================================================
// CachedClient
// ============================================================

CachedClient::CachedClient() : registry_storage_(std::make_unique<RegistryClient>()) {}

CachedClient::CachedClient(BaseClient base_client,
                           yv::cache::Cache cache,
                           yv::dist::IndexLocations index_locations)
    : registry_storage_(std::make_unique<RegistryClient>(
          std::move(base_client), std::move(cache), std::move(index_locations))) {}

CachedClient::~CachedClient() = default;
CachedClient::CachedClient(CachedClient&&) noexcept = default;
CachedClient& CachedClient::operator=(CachedClient&&) noexcept = default;

void CachedClient::set_cache_dir(const std::string& dir) {
    cache_dir_ = dir;
    registry().set_cache_dir(dir);
}

std::string CachedClient::disk_entry_path(const std::string& cache_key) const {
    std::string digest = yv::cache_key::cache_digest(cache_key);
    std::string_view shard = digest.size() >= 2 ? std::string_view(digest).substr(0, 2) : std::string_view(digest);
    return (fs::path(registry().cache().root()) / "http-v1" / "simple" / fs::path(std::string(shard)) / fs::path(digest)).string();
}

bool CachedClient::is_fresh(const std::string& cache_key, std::chrono::seconds max_age) {
    auto now = std::chrono::system_clock::now();
    if (auto it = memory_cache_.find(cache_key); it != memory_cache_.end()) {
        if (now - it->second.stored_at <= max_age) {
            return true;
        }
    }
    // Проверяем дисковую запись
    fs::path p = disk_entry_path(cache_key);
    std::error_code ec;
    if (fs::exists(p, ec) && !ec) {
        auto mtime = fs::last_write_time(p, ec);
        if (!ec) {
            auto sys_mtime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                mtime - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
            if (now - sys_mtime <= max_age) {
                return true;
            }
        }
    }
    return false;
}

std::optional<std::string> CachedClient::get_cached(const std::string& cache_key) {
    if (auto it = memory_cache_.find(cache_key); it != memory_cache_.end()) {
        return it->second.data;
    }
    std::ifstream in(disk_entry_path(cache_key), std::ios::binary);
    if (!in) return std::nullopt;
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    memory_cache_[cache_key] = MemoryEntry{std::chrono::system_clock::now(), content};
    return content;
}

void CachedClient::set_cached(const std::string& cache_key, const std::string& response) {
    memory_cache_[cache_key] = MemoryEntry{std::chrono::system_clock::now(), response};
    // Сохраняем также на диск для персистентности
    fs::path p = disk_entry_path(cache_key);
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    if (!ec) {
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        if (out) {
            out.write(response.data(), static_cast<std::streamsize>(response.size()));
        }
    }
}

std::optional<std::string> CachedClient::fetch_cached(
    std::function<std::optional<std::string>()> fetcher,
    const std::string& cache_key,
    std::chrono::seconds max_age) {
    if (is_fresh(cache_key, max_age)) {
        if (auto v = get_cached(cache_key)) {
            return v;
        }
    }
    auto fresh = fetcher();
    if (fresh.has_value()) {
        set_cached(cache_key, *fresh);
    }
    return fresh;
}

void CachedClient::clear() {
    memory_cache_.clear();
    fs::path p = fs::path(registry().cache().root()) / "http-v1";
    std::error_code ec;
    fs::remove_all(p, ec);
}

std::optional<SimpleDetailJson> CachedClient::simple_index(
    const yv::PackageName& package_name,
    const yv::dist::IndexUrl& index,
    CachePolicy policy,
    const std::map<std::string, std::string>& headers) {
    std::string url = RegistryClient::simple_url(index.url(), package_name);

    // Дедупликация in-flight запросов для одинакового URL
    if (policy == CachePolicy::UseCache) {
        std::string key = url;
        std::optional<std::string> waited = in_flight_.register_or_wait(key);
        if (waited.has_value()) {
            return SimpleDetailJson::parse(*waited, url);
        }
        auto resp = registry().simple_version_info(package_name, index, headers, policy);
        if (!resp) {
            in_flight_.done(key, "");
            return std::nullopt;
        }
        // Сериализуем обратно в JSON-представление для OnceMap и парсеров
        if (resp->from_json) {
            // Получаем сырой JSON из кэша для точной повторной выдачи
            if (auto raw = registry().fetch_simple_index(package_name.as_str(), index.url())) {
                in_flight_.done(key, *raw);
                return SimpleDetailJson::parse(*raw, resp->base_url);
            }
        }
        try {
            yv::pypi::SimpleJson sj;
            sj.meta_version = "1.1";
            sj.project_status = resp->project_status;
            sj.files = resp->files;
            std::string raw = sj.to_string();
            in_flight_.done(key, raw);
            return SimpleDetailJson::parse(raw, resp->base_url);
        } catch (...) {
            in_flight_.done(key, "");
            return std::nullopt;
        }
    }

    auto resp = registry().simple_version_info(package_name, index, headers, policy);
    if (!resp) return std::nullopt;
    yv::pypi::SimpleJson sj;
    sj.meta_version = "1.1";
    sj.project_status = resp->project_status;
    sj.files = resp->files;
    return SimpleDetailJson::parse(sj.to_string(), resp->base_url);
}

std::optional<SimpleDetailHTML> CachedClient::simple_detail_html(
    const yv::PackageName& package_name,
    const yv::dist::IndexUrl& index,
    CachePolicy policy) {
    std::string url = RegistryClient::simple_url(index.url(), package_name);
    auto raw = registry().fetch_simple_index(package_name.as_str(), index.url());
    if (!raw) return std::nullopt;
    yv::DisplaySafeUrl safe = yv::DisplaySafeUrl::parse_relaxed(url);
    return SimpleDetailHTML::parse(*raw, safe);
}

std::optional<WheelMetadataResult> CachedClient::wheel_metadata(
    const yv::filename::WheelFilename& filename,
    const yv::dist::File& dist,
    const yv::dist::IndexUrl& index,
    CachePolicy policy) {
    return registry().cached_wheel_metadata(filename, dist, index, policy);
}

// ============================================================
// PypiClient
// ============================================================

PypiClient::PypiClient() = default;
PypiClient::PypiClient(std::string index_url) : index_url_(std::move(index_url)) {}
PypiClient::~PypiClient() = default;

void PypiClient::set_cache_dir(const std::string& dir) {
    cached_client_.set_cache_dir(dir);
}

std::vector<std::string> PypiClient::fetch_package_versions(const std::string& package_name) {
    if (Connectivity::is_offline()) return {};
    yv::PackageName norm(package_name);
    yv::dist::IndexUrl idx(index_url_);
    auto files = cached_client_.registry().simple_detail_files(norm, idx);

    std::set<std::string> versions_set;
    for (const auto& file : files) {
        if (auto parsed = yv::filename::DistFilename::try_from_normalized_filename(file.filename())) {
            versions_set.insert(parsed->version().to_string());
        }
    }
    return std::vector<std::string>(versions_set.begin(), versions_set.end());
}

std::vector<yv::dist::File> PypiClient::fetch_version_files(const std::string& package_name,
                                                            const std::string& version) {
    if (Connectivity::is_offline()) return {};
    yv::PackageName norm(package_name);
    yv::dist::IndexUrl idx(index_url_);
    auto files = cached_client_.registry().simple_detail_files(norm, idx);

    std::vector<yv::dist::File> matched;
    for (auto& file : files) {
        if (auto parsed = yv::filename::DistFilename::try_from_normalized_filename(file.filename())) {
            if (parsed->version().to_string() == version) {
                matched.push_back(std::move(file));
            }
        }
    }
    return matched;
}

std::optional<yv::dist::File> PypiClient::find_best_wheel(const std::string& package_name,
                                                          const std::string& version) {
    auto files = fetch_version_files(package_name, version);
    if (files.empty()) return std::nullopt;

    // Построим теги для текущей платформы/интерпретатора (если удастся определить)
    std::optional<yv::tags::Tags> compatible_tags;
    try {
        auto platform = yv::tags::Platform::current();
        yv::tags::TagsOptions opts;
        opts.manylinux_compatible = true;
        auto built = yv::tags::Tags::from_env(platform, {3, 12}, "cpython", {3, 12}, opts);
        if (std::holds_alternative<yv::tags::Tags>(built)) {
            compatible_tags.emplace(std::move(std::get<yv::tags::Tags>(built)));
        }
    } catch (...) {}

    std::optional<yv::dist::File> best;
    yv::tags::TagPriority best_priority{0};
    bool have_best = false;

    for (const auto& file : files) {
        if (!file.filename().ends_with(".whl")) continue;
        auto wf = yv::filename::WheelFilename::parse(file.filename());
        if (!std::holds_alternative<yv::filename::WheelFilename>(wf)) continue;
        const auto& wheel = std::get<yv::filename::WheelFilename>(wf);

        if (compatible_tags.has_value()) {
            auto compat = wheel.compatibility(*compatible_tags);
            if (!compat.is_compatible()) continue;
            // Наибольший приоритет (TagPriority) побеждает
            if (!have_best || compat.get_priority() > best_priority) {
                best = file;
                best_priority = compat.get_priority();
                have_best = true;
            }
        } else {
            // Фолбэк без окружения: предпочитаем pure-python wheel (`py3-none-any`)
            bool pure = file.filename().find("-py3-none-any.whl") != std::string::npos ||
                        file.filename().find("-py2.py3-none-any.whl") != std::string::npos;
            if (!best.has_value() || pure) {
                best = file;
                if (pure) break;
            }
        }
    }
    return best;
}

std::optional<std::string> PypiClient::download_dist(const yv::dist::File& file,
                                                     const std::string& dest_dir) {
    yv::dist::IndexUrl idx(index_url_);
    if (!dest_dir.empty()) {
        fs::path out = fs::path(dest_dir) / fs::path(file.filename());
        std::error_code ec;
        fs::create_directories(dest_dir, ec);
        std::string url = file.url().is_absolute()
                              ? file.url().raw()
                              : normalize_index_base(index_url_) + file.url().raw();
        auto downloaded = cached_client_.registry().download_file(url, out.string());
        return downloaded;
    }
    auto path = cached_client_.registry().download_dist(file, idx);
    if (!path.has_value()) return std::nullopt;
    return path->string();
}

} // namespace yv::client
