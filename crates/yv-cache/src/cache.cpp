#include "yv/cache.hpp"
#include <fstream>
#include <random>
#include <chrono>
#include <algorithm>

namespace yv::cache {

// === ArchiveId ===
ArchiveId::ArchiveId() {
    static std::mt19937_64 rng(std::chrono::steady_clock::now().time_since_epoch().count());
    uint64_t val = rng();
    char buf[17];
    snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(val));
    _id = buf;
}

// === Refresh ===
Refresh Refresh::packages(const std::set<std::string>& /*pkgs*/, std::vector<fs::path> /*paths*/, Timestamp ts) {
    Refresh r;
    r.kind = RefreshKind::Packages;
    r.timestamp = ts;
    return r;
}

// === CacheBucket strings ===
std::string_view to_str(CacheBucket b) {
    switch (b) {
    case CacheBucket::BuiltWheels: return "built-wheels-v3";
    case CacheBucket::FlatIndex: return "flat-index-v0";
    case CacheBucket::Git: return "git-v0";
    case CacheBucket::Interpreters: return "interpreter-v2";
    case CacheBucket::Simple: return "simple-v12";
    case CacheBucket::Wheels: return "wheels-v1";
    case CacheBucket::Archive: return "archive-v0";
    case CacheBucket::Builds: return "builds-v0";
    case CacheBucket::Environments: return "environments-v1";
    case CacheBucket::SourceDistributions: return "sdists-v0";
    }
    return "unknown";
}

// === WheelCache ===
fs::path WheelCache::root() const {
    switch (kind) {
    case WheelCacheKind::Pypi: return "pypi";
    case WheelCacheKind::Index: return fs::path("index") / key;
    case WheelCacheKind::Url: return fs::path("url") / key;
    case WheelCacheKind::Path: return fs::path("path") / key;
    case WheelCacheKind::Editable: return fs::path("editable") / key;
    case WheelCacheKind::Git: return fs::path("git") / key / sha;
    }
    return {};
}

// === TempDir (RAII temporary directory) ===
class TempDir {
public:
    explicit TempDir(fs::path p) : _path(std::move(p)) {}
    ~TempDir() { std::error_code ec; fs::remove_all(_path, ec); }
    const fs::path& path() const { return _path; }
private:
    fs::path _path;
};

Cache Cache::temp() {
    auto tmp = fs::temp_directory_path() / fs::path("uv_cache_XXXXXX");
    // Create a unique temp dir
    std::mt19937_64 rng(std::chrono::steady_clock::now().time_since_epoch().count());
    while (true) {
        auto suffix = std::to_string(rng());
        auto p = fs::temp_directory_path() / ("uv_cache_" + suffix);
        std::error_code ec;
        if (fs::create_directories(p, ec)) {
            std::unique_ptr<TempDir> td(new TempDir(p));
            Cache c(p);
            c._temp_dir = std::move(td);
            return c;
        }
    }
}

// === Cache internals ===

static void ensure_cache_dir_tag(const fs::path& dir) {
    auto tag_path = dir / "CACHEDIR.TAG";
    constexpr const char header[] = "Signature: 8a477f597d28d172789f06886806bc55";
    std::error_code ec;
    if (fs::exists(tag_path, ec)) return;
    std::ofstream f(tag_path);
    if (f) f.write(header, sizeof(header) - 1);
}

void Cache::create_base_files() {
    std::error_code ec;
    fs::create_directories(_root, ec);
    ensure_cache_dir_tag(_root);

    // .gitignore
    auto gi = _root / ".gitignore";
    if (!fs::exists(gi)) {
        std::ofstream f(gi);
        if (f) f << "*";
    }

    // Empty .gitignore in sdists to not interfere with build backends
    auto sdists = bucket(CacheBucket::SourceDistributions);
    fs::create_directories(sdists, ec);
    auto sgi = sdists / ".gitignore";
    if (!fs::exists(sgi)) {
        std::ofstream f(sgi);
    }

    // Phony .git
    auto pg = sdists / ".git";
    if (!fs::exists(pg)) {
        std::ofstream f(pg);
    }
}

void Cache::init() {
    create_base_files();
}

Freshness Cache::freshness(const CacheEntry& entry, std::optional<std::string_view> package) const {
    if (_refresh.kind == RefreshKind::None) return Freshness::Fresh;
    if (_refresh.kind == RefreshKind::All) {
        std::error_code ec;
        if (fs::exists(entry.path(), ec)) {
            auto ts = Timestamp::from_path(entry.path());
            return ts >= _refresh.timestamp ? Freshness::Fresh : Freshness::Stale;
        }
        return Freshness::Missing;
    }
    // Packages refresh - check against timestamp
    std::error_code ec;
    if (fs::exists(entry.path(), ec)) {
        auto ts = Timestamp::from_path(entry.path());
        return ts >= _refresh.timestamp ? Freshness::Fresh : Freshness::Stale;
    }
    return Freshness::Missing;
}

bool Cache::must_revalidate_package(std::string_view /*package*/) const {
    return _refresh.must_revalidate();
}

// === Removal ===
Removal rm_rf(const fs::path& path) {
    Removal r;
    std::error_code ec;
    if (!fs::exists(path, ec)) return r;

    if (fs::is_directory(path, ec)) {
        for (auto& entry : fs::recursive_directory_iterator(path, ec)) {
            if (ec) break;
            if (entry.is_directory()) {
                r.num_dirs++;
            } else if (entry.is_regular_file() || entry.is_symlink()) {
                r.num_files++;
                r.total_bytes += entry.file_size(ec);
            }
        }
        fs::remove_all(path, ec);
        r.num_dirs++; // the root dir itself
    } else {
        r.num_files++;
        r.total_bytes += fs::file_size(path, ec);
        fs::remove(path, ec);
    }
    return r;
}

Removal Cache::clear(CleanReporter& reporter) {
    Removal total;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(_root, ec)) {
        if (ec) break;
        if (entry.path().filename() == ".lock") continue;
        total += rm_rf(entry.path());
        reporter.on_clean();
    }
    reporter.on_complete();
    return total;
}

Removal Cache::remove(std::string_view name, CleanReporter& reporter) {
    Removal total;
    // Remove package entries across all buckets
    std::error_code ec;
    for (auto bucket : {
        CacheBucket::BuiltWheels, CacheBucket::Wheels,
        CacheBucket::SourceDistributions, CacheBucket::Archive
    }) {
        auto bpath = this->bucket(bucket);
        if (!fs::exists(bpath, ec)) continue;
        for (const auto& entry : fs::directory_iterator(bpath, ec)) {
            if (ec) break;
            if (entry.is_directory() && entry.path().filename() == name) {
                total += rm_rf(entry.path());
                reporter.on_clean();
            }
        }
    }
    reporter.on_complete();
    return total;
}

Removal Cache::prune(bool /*ci*/, CleanReporter& reporter) {
    Removal total;
    // Remove dangling cache environments
    auto env_bucket = bucket(CacheBucket::Environments);
    std::error_code ec;
    if (fs::exists(env_bucket, ec)) {
        for (const auto& entry : fs::directory_iterator(env_bucket, ec)) {
            if (ec) break;
            total += rm_rf(entry.path());
            reporter.on_clean();
        }
    }

    // Remove dangling archives (not referenced by symlinks)
    auto refs = find_archive_references();
    auto arch = bucket(CacheBucket::Archive);
    if (fs::exists(arch, ec)) {
        for (const auto& entry : fs::directory_iterator(arch, ec)) {
            if (ec) break;
            auto canon = fs::canonical(entry.path(), ec);
            if (!ec && !refs.contains(canon)) {
                total += rm_rf(entry.path());
                reporter.on_clean();
            }
        }
    }
    reporter.on_complete();
    return total;
}

std::unordered_map<fs::path, std::vector<fs::path>> Cache::find_archive_references() const {
    std::unordered_map<fs::path, std::vector<fs::path>> refs;
    for (auto bucket : {CacheBucket::SourceDistributions, CacheBucket::Wheels}) {
        auto bp = this->bucket(bucket);
        std::error_code ec;
        if (!fs::exists(bp, ec)) continue;
        for (auto it = fs::recursive_directory_iterator(bp, ec); it != fs::recursive_directory_iterator(); ++it) {
            if (ec) break;
            if (it->is_symlink()) {
                auto target = fs::read_symlink(it->path(), ec);
                if (!ec)
                    refs[fs::absolute(target, it->path().parent_path())].push_back(it->path());
            }
        }
    }
    return refs;
}

ArchiveId Cache::persist(const fs::path& temp_dir, const fs::path& dest) {
    auto id = ArchiveId();
    auto archive_entry = entry(CacheBucket::Archive, "", id.str());
    std::error_code ec;
    fs::create_directories(archive_entry.dir(), ec);
    fs::rename(temp_dir, archive_entry.path(), ec);
    fs::create_directories(dest.parent_path(), ec);
    create_link(id, dest);
    return id;
}

void Cache::create_link(const ArchiveId& id, const fs::path& dst) {
    auto src = archive(id);
    std::error_code ec;
    // On Unix: symlink; on Windows: write link file
#ifdef _WIN32
    std::ofstream f(dst);
    if (f) f << "archive-v" << static_cast<int>(ARCHIVE_VERSION) << "/" << id.str();
#else
    fs::create_symlink(src, dst, ec);
#endif
}

fs::path Cache::resolve_link(const fs::path& link_path) const {
    std::error_code ec;
#ifdef _WIN32
    std::ifstream f(link_path);
    if (!f) return {};
    std::string content;
    std::getline(f, content);
    // Parse "archive-v0/<id>"
    auto slash = content.find('/');
    if (slash == std::string::npos) return {};
    auto id_str = content.substr(slash + 1);
    return archive(ArchiveId(id_str));
#else
    return fs::canonical(link_path, ec);
#endif
}

} // namespace yv::cache
