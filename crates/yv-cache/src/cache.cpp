#include "yv/cache.hpp"
#include "yv/dirs.hpp"
#include "yv/fs.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <random>
#include <string>
#include <unordered_set>
#include <vector>

namespace yv::cache {

// ============================================================================
// ArchiveId и ArchiveLink
// ============================================================================

ArchiveId::ArchiveId() : _id(yv::Id::secure().to_string()), _id_path(_id) {}

ArchiveId::ArchiveId(std::string id) : _id(std::move(id)), _id_path(_id) {}

std::string ArchiveLink::to_string() const {
    return "archive-v" + std::to_string(static_cast<int>(version)) + "/" + id.str();
}

std::optional<ArchiveLink> ArchiveLink::parse(std::string_view s) {
    auto slash = s.find('/');
    if (slash == std::string_view::npos) return std::nullopt;
    std::string_view prefix = s.substr(0, slash);
    std::string_view id_part = s.substr(slash + 1);
    if (prefix.empty() || id_part.empty()) return std::nullopt;
    constexpr std::string_view kPrefix = "archive-v";
    if (!prefix.starts_with(kPrefix)) return std::nullopt;
    std::string_view ver_str = prefix.substr(kPrefix.size());
    if (ver_str.empty() || ver_str.size() > 3) return std::nullopt;
    for (char c : ver_str) {
        if (c < '0' || c > '9') return std::nullopt;
    }
    uint8_t ver = static_cast<uint8_t>(std::stoi(std::string(ver_str)));
    return ArchiveLink{ArchiveId::from_str(id_part), ver};
}

// ============================================================================
// Refresh
// ============================================================================

Refresh Refresh::packages(const std::set<std::string>& pkgs, std::vector<fs::path> p, Timestamp ts) {
    Refresh r;
    r.kind = RefreshKind::Packages;
    r.package_set = pkgs;
    r.package_list.assign(pkgs.begin(), pkgs.end());
    r.paths = std::move(p);
    r.timestamp = ts;
    return r;
}

Refresh Refresh::from_args(std::optional<bool> refresh, std::vector<std::string> refresh_package) {
    Timestamp now = Timestamp::now();
    if (refresh.has_value()) {
        if (*refresh) {
            return Refresh::all(now);
        }
        return Refresh::none(now);
    }
    if (refresh_package.empty()) {
        return Refresh::none(now);
    }
    return Refresh::packages(std::move(refresh_package), {}, now);
}

Refresh Refresh::combine(const Refresh& other) const {
    Timestamp max_ts = (timestamp >= other.timestamp) ? timestamp : other.timestamp;
    if (kind == RefreshKind::All || other.kind == RefreshKind::All) {
        return Refresh::all(max_ts);
    }
    if (kind == RefreshKind::None && other.kind == RefreshKind::None) {
        return Refresh::none(max_ts);
    }
    if (kind == RefreshKind::None) {
        Refresh r = other;
        r.timestamp = max_ts;
        return r;
    }
    if (other.kind == RefreshKind::None) {
        Refresh r = *this;
        r.timestamp = max_ts;
        return r;
    }
    // Обе Packages: объединяем
    std::vector<std::string> merged_pkgs = package_list;
    merged_pkgs.insert(merged_pkgs.end(), other.package_list.begin(), other.package_list.end());
    std::vector<fs::path> merged_paths = paths;
    merged_paths.insert(merged_paths.end(), other.paths.begin(), other.paths.end());
    Refresh r;
    r.kind = RefreshKind::Packages;
    r.package_list = std::move(merged_pkgs);
    r.package_set = package_set;
    r.package_set.insert(other.package_set.begin(), other.package_set.end());
    r.paths = std::move(merged_paths);
    r.timestamp = max_ts;
    return r;
}

// ============================================================================
// CacheEntry / CacheShard
// ============================================================================

CacheEntry::CacheEntry(fs::path path) : _path(std::move(path)), _dir(_path.parent_path()) {}

CacheEntry::CacheEntry(const fs::path& dir, const fs::path& file)
    : _path(dir / file), _dir(dir) {}

fs::path CacheEntry::dir() const {
    return _dir;
}

CacheShard CacheEntry::shard() const {
    return CacheShard(dir());
}

CacheEntry CacheEntry::with_file(const fs::path& file) const {
    return CacheEntry(dir(), file);
}

// ============================================================================
// CacheBucket
// ============================================================================

std::string_view to_str(CacheBucket b) {
    switch (b) {
        case CacheBucket::Wheels: return "wheels-v8";
        case CacheBucket::SourceDistributions:
        case CacheBucket::SourceDist: return "sdists-v11";
        case CacheBucket::FlatIndex: return "flat-index-v7";
        case CacheBucket::Git: return "git-v2";
        case CacheBucket::Interpreter: return "interpreter-v6";
        case CacheBucket::Simple: return "simple-v28";
        case CacheBucket::Archive: return "archive-v0";
        case CacheBucket::ArchiveMetadata: return "archive-metadata-v0";
        case CacheBucket::Files: return "files-v0";
        case CacheBucket::Builds:
        case CacheBucket::BuiltWheels: return "builds-v0";
        case CacheBucket::Environments: return "environments-v2";
        case CacheBucket::Python: return "python-v1";
        case CacheBucket::Binaries: return "binaries-v0";
        case CacheBucket::Osv: return "osv-v1";
        case CacheBucket::Http: return "http-v1";
    }
    return "unknown";
}

const std::vector<CacheBucket>& all_cache_buckets() {
    static const std::vector<CacheBucket> kBuckets = {
        CacheBucket::Wheels,
        CacheBucket::SourceDistributions,
        CacheBucket::FlatIndex,
        CacheBucket::Git,
        CacheBucket::Interpreter,
        CacheBucket::Simple,
        CacheBucket::Archive,
        CacheBucket::ArchiveMetadata,
        CacheBucket::Files,
        CacheBucket::Builds,
        CacheBucket::Environments,
        CacheBucket::Python,
        CacheBucket::Binaries,
        CacheBucket::Osv,
    };
    return kBuckets;
}

// ============================================================================
// WheelCache
// ============================================================================

std::string_view wheel_cache_kind_str(WheelCacheKind k) {
    switch (k) {
        case WheelCacheKind::Pypi: return "pypi";
        case WheelCacheKind::Index: return "index";
        case WheelCacheKind::Url: return "url";
        case WheelCacheKind::Path: return "path";
        case WheelCacheKind::Editable: return "editable";
        case WheelCacheKind::Git: return "git";
    }
    return "pypi";
}

fs::path WheelCache::root() const {
    switch (kind) {
        case WheelCacheKind::Pypi:
            return "pypi";
        case WheelCacheKind::Index:
            return fs::path("index") / fs::path(key);
        case WheelCacheKind::Url:
            return fs::path("url") / fs::path(key);
        case WheelCacheKind::Path:
            return fs::path("path") / fs::path(key);
        case WheelCacheKind::Editable:
            return fs::path("editable") / fs::path(key);
        case WheelCacheKind::Git:
            return fs::path("git") / fs::path(key) / fs::path(sha);
    }
    return {};
}

WheelCache WheelCache::from_url(WheelCacheKind k, const std::string& url) {
    std::string digest;
    try {
        yv::cache_key::CanonicalUrl canon(url);
        digest = yv::cache_key::cache_digest(canon.str());
    } catch (...) {
        // Локальные пути без схемы URL хешируем напрямую.
        digest = yv::cache_key::cache_digest(url);
    }
    switch (k) {
        case WheelCacheKind::Pypi: return pypi();
        case WheelCacheKind::Index: return index(std::move(digest));
        case WheelCacheKind::Url: return WheelCache::url(std::move(digest));
        case WheelCacheKind::Path: return path(std::move(digest));
        case WheelCacheKind::Editable: return editable(std::move(digest));
        case WheelCacheKind::Git: return git(std::move(digest), "");
    }
    return pypi();
}

WheelCache WheelCache::git_from_url(const std::string& url, const std::string& commit_sha) {
    std::string digest;
    try {
        yv::cache_key::CanonicalUrl canon = yv::cache_key::CanonicalUrl::for_git_source(
            yv::DisplaySafeUrl::parse(url));
        digest = yv::cache_key::cache_digest(canon.str());
    } catch (...) {
        yv::cache_key::CanonicalUrl canon(url);
        digest = yv::cache_key::cache_digest(canon.str());
    }
    return git(std::move(digest), commit_sha);
}

// ============================================================================
// TempDir владение и создание Cache
// ============================================================================

namespace {

std::unique_ptr<yv::fs_util::TempDir> make_temp_cache_dir() {
    // TempDir в yv::fs_util создаёт каталог сам и удаляет при уничтожении
    auto td = std::make_unique<yv::fs_util::TempDir>("yv-cache-");
    yv::fs_util::ensure_cache_dir_tag(td->path());
    return td;
}

} // namespace

Cache::Cache(fs::path root)
    : _root(std::move(root))
    , _refresh(Refresh::none(Timestamp::now()))
    , _temp_dir(nullptr)
    , _removal_accounting(RemovalAccounting::Coarse) {}

Cache::Cache(Cache&& other) noexcept = default;
Cache& Cache::operator=(Cache&& other) noexcept = default;
Cache::~Cache() = default;

Cache Cache::temp() {
    auto td = make_temp_cache_dir();
    Cache c(td->path());
    c._refresh = Refresh::none(Timestamp::now());
    c._temp_dir = std::move(td);
    return c;
}

fs::path default_cache_dir() {
    if (auto env_cache = yv::dirs::cached_dir_from_env()) {
        return *env_cache;
    }
    if (auto legacy = yv::dirs::legacy_user_cache_dir(); legacy && fs::exists(*legacy)) {
        return *legacy;
    }
    if (auto uc = yv::dirs::user_cache_dir()) {
        return *uc;
    }
    return fs::path(".uv_cache");
}

Cache Cache::from_settings(bool no_cache, std::optional<fs::path> cache_dir) {
    if (no_cache) {
        return Cache::temp();
    }
    if (cache_dir.has_value()) {
        return Cache(*cache_dir);
    }
    return Cache(default_cache_dir());
}

Cache& Cache::with_removal_accounting(RemovalAccounting acct) {
    if (acct == RemovalAccounting::Fine && !yv::fs_util::supports_fine_grained_accounting()) {
        _removal_accounting = RemovalAccounting::Coarse;
    } else {
        _removal_accounting = acct;
    }
    return *this;
}

yv::fs_util::TempDir Cache::venv_dir() const {
    auto builds = bucket(CacheBucket::Builds);
    std::error_code ec;
    fs::create_directories(builds, ec);
    fs::path parent = fs::temp_directory_path(ec);
    if (ec || parent.empty()) parent = "/tmp";
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist;
    for (int i = 0; i < 32; ++i) {
        fs::path cand = builds / ("yv-venv-" + std::to_string(dist(gen)));
        if (fs::create_directories(cand, ec) && !ec) {
            return yv::fs_util::TempDir(std::move(cand), true);
        }
    }
    throw fs::filesystem_error("Cache::venv_dir", builds, ec);
}

yv::fs_util::TempDir Cache::build_dir() const {
    auto builds = bucket(CacheBucket::Builds);
    std::error_code ec;
    fs::create_directories(builds, ec);
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist;
    for (int i = 0; i < 32; ++i) {
        fs::path cand = builds / ("yv-build-" + std::to_string(dist(gen)));
        if (fs::create_directories(cand, ec) && !ec) {
            return yv::fs_util::TempDir(std::move(cand), true);
        }
    }
    throw fs::filesystem_error("Cache::build_dir", builds, ec);
}

// ============================================================================
// Инициализация кэша и CACHEDIR.TAG
// ============================================================================

void Cache::create_base_files() const {
    std::error_code ec;
    fs::create_directories(_root, ec);

    // CACHEDIR.TAG по спецификации https://bford.info/cachedir/
    yv::fs_util::ensure_cache_dir_tag(_root);

    // .gitignore с "*"
    auto gi = _root / ".gitignore";
    if (!fs::exists(gi, ec)) {
        std::ofstream f(gi, std::ios::binary);
        if (f) f << "*";
    }

    // Пустой .gitignore в sdists-v*, чтобы не мешать сборке build-backend'ами
    auto sdists = bucket(CacheBucket::SourceDistributions);
    fs::create_directories(sdists, ec);
    auto sgi = sdists / ".gitignore";
    if (!fs::exists(sgi, ec)) {
        std::ofstream f(sgi, std::ios::binary);
    }

    // Фиктивный .git в sdists-v*, изолирующий от внешнего Git-репозитория
    auto pg = sdists / ".git";
    if (!fs::exists(pg, ec)) {
        std::ofstream f(pg, std::ios::binary);
    }
}

void Cache::init() {
    create_base_files();
}

// ============================================================================
// Свежесть и перепроверка
// ============================================================================

bool Cache::must_revalidate_package(std::string_view package) const {
    switch (_refresh.kind) {
        case RefreshKind::None: return false;
        case RefreshKind::All: return true;
        case RefreshKind::Packages: return _refresh.contains_package(package);
    }
    return false;
}

bool Cache::must_revalidate_path(const fs::path& path) const {
    switch (_refresh.kind) {
        case RefreshKind::None: return false;
        case RefreshKind::All: return true;
        case RefreshKind::Packages: {
            for (const auto& target : _refresh.paths) {
                if (auto same = yv::fs_util::is_same_file_allow_missing(path, target);
                    same.has_value() && *same) {
                    return true;
                }
            }
            return false;
        }
    }
    return false;
}

Freshness Cache::freshness(const CacheEntry& entry,
                           std::optional<std::string_view> package,
                           std::optional<fs::path> path) const {
    Timestamp cutoff = _refresh.timestamp;
    switch (_refresh.kind) {
        case RefreshKind::None:
            return Freshness::Fresh;
        case RefreshKind::All:
            break;
        case RefreshKind::Packages: {
            bool matches = false;
            if (package.has_value()) {
                matches = _refresh.contains_package(*package);
            } else if (path.has_value()) {
                matches = must_revalidate_path(*path);
            } else {
                matches = true;  // как в upstream: is_none_or для package
            }
            if (!matches) return Freshness::Fresh;
            break;
        }
    }

    std::error_code ec;
    auto st = fs::status(entry.path(), ec);
    if (ec) {
        if (ec == std::errc::no_such_file_or_directory) return Freshness::Missing;
        return Freshness::Missing;
    }
    if (!fs::exists(st)) return Freshness::Missing;

    auto ts = Timestamp::from_path(entry.path());
    return ts >= cutoff ? Freshness::Fresh : Freshness::Stale;
}

// ============================================================================
// Ссылки на архивы, persist, links
// ============================================================================

void Cache::create_link(const ArchiveId& id, const fs::path& dst) {
    std::error_code ec;
    if (dst.has_parent_path()) {
        fs::create_directories(dst.parent_path(), ec);
    }
#ifdef _WIN32
    ArchiveLink link = ArchiveLink::create(id);
    yv::fs_util::write_new_or_replace(dst, link.to_string());
#else
    fs::path src = archive(id);
    if (dst.has_parent_path()) {
        if (auto rel = yv::fs_util::relative_to(src, dst.parent_path())) {
            src = *rel;
        }
    }
    yv::fs_util::replace_symlink(src, dst);
#endif
}

fs::path Cache::resolve_link(const fs::path& link_path) const {
    std::error_code ec;
#ifdef _WIN32
    std::ifstream f(link_path);
    if (!f) return {};
    std::string content;
    std::getline(f, content);
    auto parsed = ArchiveLink::parse(content);
    if (!parsed.has_value() || parsed->version != ARCHIVE_VERSION) return {};
    fs::path target = archive(parsed->id);
    if (!fs::exists(target, ec)) return {};
    return fs::canonical(target, ec);
#else
    // Разрешить только существующий симлинк, не падая при отсутствии
    auto st = fs::symlink_status(link_path, ec);
    if (ec || !fs::is_symlink(st)) return {};
    return fs::canonical(link_path, ec);
#endif
}

ArchiveId Cache::persist(const fs::path& temp_dir, const fs::path& dest) {
    ArchiveId id;
    auto archive_entry = entry(CacheBucket::Archive, "", fs::path(id.str()));
    std::error_code ec;
    fs::create_directories(archive_entry.dir(), ec);
    yv::fs_util::rename_with_retry(temp_dir, archive_entry.path());
    if (dest.has_parent_path()) {
        fs::create_directories(dest.parent_path(), ec);
    }
    create_link(id, dest);
    return id;
}

ArchiveId Cache::persist_with_id(const fs::path& temp_dir,
                                 const fs::path& dest,
                                 ArchiveId id,
                                 const std::function<bool(const fs::path&)>& can_reuse) {
    auto archive_entry = entry(CacheBucket::Archive, "", fs::path(id.str()));
    std::error_code ec;
    fs::create_directories(archive_entry.dir(), ec);

    bool renamed = false;
    try {
        yv::fs_util::rename_with_retry(temp_dir, archive_entry.path());
        renamed = true;
    } catch (const std::exception&) {
        if (!fs::is_directory(archive_entry.path(), ec)) {
            throw;
        }
        if (can_reuse && !can_reuse(archive_entry.path())) {
            // Существующий каталог может использоваться другими записями — сохраняем его,
            // новый каталог сохраняем под свежим ID
            return persist(temp_dir, dest);
        }
    }
    (void)renamed;

    if (dest.has_parent_path()) {
        fs::create_directories(dest.parent_path(), ec);
    }
    create_link(id, dest);
    return id;
}

// ============================================================================
// Поиск ссылок на архивы, очистка, удаление пакетов и prune
// ============================================================================

std::unordered_map<fs::path, std::vector<fs::path>> Cache::find_archive_references() const {
    std::unordered_map<fs::path, std::vector<fs::path>> refs;
    std::error_code ec;

    auto should_skip_entry = [](const fs::directory_entry& e) -> bool {
        std::string fname = e.path().filename().string();
        if (fname == "src" || fname == ".lock" || fname == ".gitignore") return true;
        std::string ext = e.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return ext == ".lock" || ext == ".whl" || ext == ".http"
            || ext == ".rev" || ext == ".msgpack";
    };

    for (auto bucket_kind : {CacheBucket::SourceDistributions, CacheBucket::Wheels}) {
        auto bp = bucket(bucket_kind);
        if (!fs::is_directory(bp, ec)) continue;

        for (auto it = fs::recursive_directory_iterator(
                 bp, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            if (ec) break;
            if (should_skip_entry(*it)) {
                if (it->is_directory()) it.disable_recursion_pending();
                continue;
            }

            bool is_link = false;
            auto st = it->symlink_status(ec);
            if (ec) continue;
#ifdef _WIN32
            is_link = fs::is_regular_file(st);
#else
            is_link = fs::is_symlink(st);
#endif
            if (!is_link) continue;

            auto target = resolve_link(it->path());
            if (!target.empty()) {
                refs[target].push_back(it->path());
            }
        }
    }
    return refs;
}

Removal Cache::clear(CleanReporter& reporter) {
    return rm_rf_with_report(_root, true, &reporter);
}

Removal Cache::remove(std::string_view name, CleanReporter& reporter) {
    Removal summary;
    std::error_code ec;
    std::string pkg_name(name);

    // Собираем ссылки на архивы ДО удаления записей
    auto references = find_archive_references();

    auto remove_if_exists = [&](const fs::path& p) {
        if (fs::exists(p, ec) || fs::is_symlink(p, ec)) {
            summary += rm_rf_with_report(p, false, &reporter);
        }
    };

    // Wheels: pypi/<pkg>, index/<digest>/<pkg>, url/<digest>/<pkg>
    {
        auto root = bucket(CacheBucket::Wheels);
        remove_if_exists(root / "pypi" / pkg_name);
        for (const auto& dir : yv::fs_util::directories(root / "index")) {
            remove_if_exists(dir / pkg_name);
        }
        for (const auto& dir : yv::fs_util::directories(root / "url")) {
            remove_if_exists(dir / pkg_name);
        }
    }

    // SourceDistributions: pypi/<pkg>, index/<digest>/<pkg>, url/path/git по metadata.msgpack
    {
        auto root = bucket(CacheBucket::SourceDistributions);
        remove_if_exists(root / "pypi" / pkg_name);
        for (const auto& dir : yv::fs_util::directories(root / "index")) {
            remove_if_exists(dir / pkg_name);
        }

        auto is_match = [&](const fs::path& version_dir) -> bool {
            std::error_code mec;
            // Проверяем metadata.msgpack на глубине 0..2, пропуская src
            if (!fs::is_directory(version_dir, mec)) return false;
            for (auto it = fs::recursive_directory_iterator(
                     version_dir, fs::directory_options::skip_permission_denied, mec);
                 it != fs::recursive_directory_iterator();
                 it.increment(mec)) {
                if (mec) break;
                if (it->path().filename() == "src" && it->is_directory()) {
                    it.disable_recursion_pending();
                    continue;
                }
                if (it.depth() > 2) {
                    if (it->is_directory()) it.disable_recursion_pending();
                    continue;
                }
                if (it->path().filename() == "metadata.msgpack" && it->is_regular_file(mec)) {
                    std::ifstream f(it->path(), std::ios::binary);
                    if (!f) continue;
                    std::string content((std::istreambuf_iterator<char>(f)),
                                        std::istreambuf_iterator<char>());
                    if (content.find(pkg_name) != std::string::npos) {
                        return true;
                    }
                }
            }
            return false;
        };

        for (const auto& url_dir : yv::fs_util::directories(root / "url")) {
            for (const auto& ver_dir : yv::fs_util::directories(url_dir)) {
                if (is_match(ver_dir)) {
                    remove_if_exists(url_dir);
                    break;
                }
            }
        }
        for (const auto& path_dir : yv::fs_util::directories(root / "path")) {
            for (const auto& ver_dir : yv::fs_util::directories(path_dir)) {
                if (is_match(ver_dir)) {
                    remove_if_exists(path_dir);
                    break;
                }
            }
        }
        for (const auto& repo_dir : yv::fs_util::directories(root / "git")) {
            for (const auto& sha_dir : yv::fs_util::directories(repo_dir)) {
                if (is_match(sha_dir)) {
                    remove_if_exists(sha_dir);
                }
            }
        }
    }

    // Simple: pypi/<name>.rkyv, index/<digest>/<name>.rkyv
    {
        auto root = bucket(CacheBucket::Simple);
        remove_if_exists(root / "pypi" / (pkg_name + ".rkyv"));
        for (const auto& dir : yv::fs_util::directories(root / "index")) {
            remove_if_exists(dir / (pkg_name + ".rkyv"));
        }
    }

    // FlatIndex удаляется целиком (паритет с upstream)
    remove_if_exists(bucket(CacheBucket::FlatIndex));

    // Удаляем осиротевшие архивы только внутри archive-v0
    if (!references.empty()) {
        fs::path archive_root = fs::canonical(_root, ec) / fs::path(to_str(CacheBucket::Archive));
        for (const auto& [target, ref_paths] : references) {
            bool inside_archive = false;
            std::string tstr = target.generic_string();
            std::string astr = archive_root.generic_string();
            if (tstr == astr ||
                (tstr.size() > astr.size() && tstr.compare(0, astr.size(), astr) == 0 &&
                 tstr[astr.size()] == '/')) {
                inside_archive = true;
            }
            if (!inside_archive) continue;

            bool any_exists = false;
            for (const auto& rp : ref_paths) {
                if (fs::exists(rp, ec)) {
                    any_exists = true;
                    break;
                }
            }
            if (!any_exists) {
                summary += rm_rf_with_report(target, false, &reporter);
            }
        }
    }

    reporter.on_complete();
    return summary;
}

Removal Cache::prune_archive_metadata(CleanReporter& reporter) {
    Removal summary;
    auto metadata = bucket(CacheBucket::ArchiveMetadata);
    std::error_code ec;
    if (!fs::exists(metadata, ec) || fs::is_symlink(metadata, ec)) {
        return summary;
    }
    auto archives = bucket(CacheBucket::Archive);
    for (const auto& path : yv::fs_util::files(metadata)) {
        std::string fname = path.filename().string();
        if (!fs::exists(archives / fname, ec) && !fs::is_symlink(archives / fname, ec)) {
            summary += rm_rf_with_report(path, false, &reporter);
        }
    }
    return summary;
}

Removal Cache::prune_archive_files(CleanReporter& reporter) {
    Removal summary;
    auto root = bucket(CacheBucket::Files);
    if (!fs::exists(root)) return summary;

    std::error_code ec;
    std::vector<fs::path> dirs;
    for (auto it = fs::recursive_directory_iterator(
             root, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        if (ec) break;
        auto st = it->symlink_status(ec);
        if (ec) continue;
        if (fs::is_regular_file(st) && !fs::is_symlink(st)) {
            uint64_t nlinks = yv::fs_util::hardlink_count(it->path());
            if (nlinks == 1) {
                summary += rm_rf_with_report(it->path(), false, &reporter);
            }
        } else if (fs::is_directory(st)) {
            dirs.push_back(it->path());
        }
    }
    std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) {
        return a.generic_string().size() > b.generic_string().size();
    });
    for (const auto& d : dirs) {
        std::error_code rec;
        fs::remove(d, rec);
        if (!rec) summary.num_dirs += 1;
    }
    return summary;
}

Removal Cache::prune(bool ci, CleanReporter& reporter) {
    Removal summary;
    std::error_code ec;

    // 1. Удаляем устаревшие/посторонние корзины и файлы верхнего уровня
    std::unordered_set<std::string> known_buckets;
    for (auto b : all_cache_buckets()) {
        known_buckets.insert(std::string(to_str(b)));
    }
    known_buckets.insert("http-v1");

    if (fs::exists(_root, ec)) {
        for (const auto& entry : fs::directory_iterator(_root, ec)) {
            if (ec) break;
            std::string fname = entry.path().filename().string();
            if (fname == "CACHEDIR.TAG" || fname == ".gitignore" ||
                fname == ".git" || fname == ".lock") {
                continue;
            }
            auto st = entry.symlink_status(ec);
            if (fs::is_directory(st) && !fs::is_symlink(st)) {
                if (!known_buckets.contains(fname)) {
                    summary += rm_rf_with_report(entry.path(), false, &reporter);
                }
            } else {
                summary += rm_rf_with_report(entry.path(), false, &reporter);
            }
        }
    }

    // 2. Удаляем все кэшированные окружения (environments-v2)
    {
        auto env_bucket = bucket(CacheBucket::Environments);
        if (fs::is_directory(env_bucket, ec)) {
            for (const auto& entry : fs::directory_iterator(env_bucket, ec)) {
                if (ec) break;
                summary += rm_rf_with_report(entry.path(), false, &reporter);
            }
        }
    }

    // 3. Удаляем временные окружения сборки (builds-v0)
    {
        auto builds_bucket = bucket(CacheBucket::Builds);
        if (fs::is_directory(builds_bucket, ec)) {
            for (const auto& entry : fs::directory_iterator(builds_bucket, ec)) {
                if (ec) break;
                summary += rm_rf_with_report(entry.path(), false, &reporter);
            }
        }
    }

    // 4. В режиме CI удаляем распакованные wheel и содержимое sdist-сборок (кроме .whl и metadata.msgpack)
    if (ci) {
        auto wheels_bucket = bucket(CacheBucket::Wheels);
        if (fs::is_directory(wheels_bucket, ec)) {
            for (const auto& entry : fs::directory_iterator(wheels_bucket, ec)) {
                if (ec) break;
                // Как в upstream: path.is_dir() следует по ссылке для проверки,
                // но rm_rf_with_report удаляет только сам симлинк без обхода цели
                if (entry.is_directory(ec)) {
                    summary += rm_rf_with_report(entry.path(), false, &reporter);
                }
            }
        }

        auto sdists_bucket = bucket(CacheBucket::SourceDistributions);
        if (fs::is_directory(sdists_bucket, ec)) {
            for (auto it = fs::recursive_directory_iterator(
                     sdists_bucket, fs::directory_options::skip_permission_denied, ec);
                 it != fs::recursive_directory_iterator();
                 it.increment(ec)) {
                if (ec) break;
                if (!fs::is_directory(it->symlink_status(ec))) continue;
                if (!fs::exists(it->path() / "metadata.msgpack", ec)) continue;

                for (const auto& child : fs::directory_iterator(it->path(), ec)) {
                    std::string cname = child.path().filename().string();
                    if (cname == "metadata.msgpack") continue;
                    std::string ext = child.path().extension().string();
                    std::transform(ext.begin(), ext.end(), ext.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (cname != "src" && child.is_directory(ec) &&
                        fs::exists(child.path() / "metadata.msgpack", ec)) {
                        continue;
                    }
                    if (ext == ".whl") continue;
                    summary += rm_rf_with_report(child.path(), false, &reporter);
                }
            }
        }
    }

    // 5. Удаляем неиспользуемые архивы в archive-v0
    {
        auto refs = find_archive_references();
        auto archive_bucket = bucket(CacheBucket::Archive);
        if (fs::is_directory(archive_bucket, ec)) {
            for (const auto& entry : fs::directory_iterator(archive_bucket, ec)) {
                if (ec) break;
                auto st = entry.symlink_status(ec);
                if (fs::is_symlink(st)) {
                    // Дangling-симлинк внутри archive-v0 — удаляем сам симлинк, не следуя
                    summary += rm_rf_with_report(entry.path(), false, &reporter);
                    continue;
                }
                auto canon = fs::canonical(entry.path(), ec);
                if (!ec) {
                    if (!refs.contains(canon)) {
                        summary += rm_rf_with_report(entry.path(), false, &reporter);
                    }
                } else {
                    ec.clear();
                    summary += rm_rf_with_report(entry.path(), false, &reporter);
                }
            }
        }
    }

    // 6. Метаданные архивов и content-addressed files-v0
    summary += prune_archive_metadata(reporter);
    if (ci) {
        summary += rm_rf_with_report(bucket(CacheBucket::Files), false, &reporter);
    } else {
        summary += prune_archive_files(reporter);
    }

    reporter.on_complete();
    return summary;
}

// ============================================================================
// CacheCleanup
// ============================================================================

CacheCleanup::CacheCleanup(Cache cache)
    : _cache(std::make_unique<Cache>(std::move(cache))) {}

CacheCleanup::~CacheCleanup() = default;
CacheCleanup::CacheCleanup(CacheCleanup&&) noexcept = default;
CacheCleanup& CacheCleanup::operator=(CacheCleanup&&) noexcept = default;

const Cache& CacheCleanup::cache() const noexcept { return *_cache; }
Cache& CacheCleanup::cache() noexcept { return *_cache; }

Removal CacheCleanup::clear(CleanReporter& reporter) {
    return _cache->clear(reporter);
}

Removal CacheCleanup::remove(std::string_view name, CleanReporter& reporter) {
    return _cache->remove(name, reporter);
}

Removal CacheCleanup::prune_archive_metadata(CleanReporter& reporter) {
    return _cache->prune_archive_metadata(reporter);
}

Removal CacheCleanup::prune_archive_files(CleanReporter& reporter) {
    return _cache->prune_archive_files(reporter);
}

Removal CacheCleanup::prune(bool ci, CleanReporter& reporter) {
    return _cache->prune(ci, reporter);
}

std::optional<CacheCleanup> Cache::into_cleanup(bool force) const {
    if (force || yv::fs_util::has_cachedir_tag(_root)) {
        return CacheCleanup(Cache(_root));
    }

    // Пустой кэш может содержать лишь .lock, созданный текущей командой
    std::error_code ec;
    if (fs::is_directory(_root, ec)) {
        std::vector<fs::path> entries;
        for (const auto& entry : fs::directory_iterator(_root, ec)) {
            if (ec) break;
            entries.push_back(entry.path());
        }
        if (entries.empty()) {
            return CacheCleanup(Cache(_root));
        }
        if (entries.size() == 1 && entries[0].filename() == ".lock" &&
            fs::is_regular_file(entries[0], ec)) {
            return CacheCleanup(Cache(_root));
        }
    }
    return std::nullopt;
}

} // namespace yv::cache
