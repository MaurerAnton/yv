#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <variant>
#include <memory>
#include <functional>
#include <system_error>
#include <unordered_map>
#include <set>
#include <cstdint>

#include "yv/cache_info.hpp"

namespace fs = std::filesystem;

namespace yv::cache {

using yv::cache_info::Timestamp;

// === ArchiveId ===
/// Unique identifier for an archive in the cache.

class ArchiveId {
public:
    ArchiveId();
    explicit ArchiveId(std::string id) : _id(std::move(id)) {}
    const std::string& str() const { return _id; }
    operator std::string_view() const { return _id; }
    bool operator==(const ArchiveId& o) const = default;
private:
    std::string _id;
};

// === Freshness ===
/// Whether a cache entry is fresh, stale, or missing.

enum class Freshness {
    Fresh,
    Stale,
    Missing,
};

// === Refresh ===
/// Cache refresh policy.

enum class RefreshKind { None, All, Packages };

struct Refresh {
    RefreshKind kind;
    Timestamp timestamp;        // cutoff timestamp

    static Refresh none() { return {RefreshKind::None, Timestamp::now()}; }
    static Refresh all(Timestamp ts) { return {RefreshKind::All, ts}; }
    static Refresh packages(const std::set<std::string>& pkgs, std::vector<fs::path> paths, Timestamp ts);

    bool must_revalidate() const { return kind != RefreshKind::None; }
};

// === CacheEntry / CacheShard ===
/// Path helpers for cache entries.

class CacheEntry {
public:
    explicit CacheEntry(fs::path path) : _path(std::move(path)) {}
    CacheEntry(const fs::path& dir, const fs::path& file) : _path(dir / file) {}

    const fs::path& path() const { return _path; }
    fs::path dir() const { return _path.parent_path(); }
    CacheEntry with_file(const fs::path& file) const { return CacheEntry(dir(), file); }
    std::string display_path() const { return _path.string(); }

private:
    fs::path _path;
};

class CacheShard {
public:
    explicit CacheShard(fs::path path) : _path(std::move(path)) {}

    CacheEntry entry(const fs::path& file) const { return CacheEntry(_path, file); }
    CacheShard shard(const fs::path& subdir) const { return CacheShard(_path / subdir); }
    const fs::path& path() const { return _path; }

private:
    fs::path _path;
};

// === CacheBucket ===
/// Different categories of cached data.

enum class CacheBucket {
    BuiltWheels,
    FlatIndex,
    Git,
    Interpreters,
    Simple,
    Wheels,
    Archive,
    Builds,
    Environments,
    SourceDistributions,
};

std::string_view to_str(CacheBucket b);

// === WheelCache ===
/// Key structure for wheel caching.

enum class WheelCacheKind {
    Pypi,
    Index,
    Url,
    Path,
    Editable,
    Git,
};

struct WheelCache {
    WheelCacheKind kind;
    std::string key;  // URL digest or other identifier
    std::string sha;  // for Git: the commit SHA

    static WheelCache pypi() { return {WheelCacheKind::Pypi}; }
    static WheelCache index(std::string digest) { return {WheelCacheKind::Index, std::move(digest)}; }
    static WheelCache url(std::string digest) { return {WheelCacheKind::Url, std::move(digest)}; }
    static WheelCache path(std::string digest) { return {WheelCacheKind::Path, std::move(digest)}; }
    static WheelCache editable(std::string digest) { return {WheelCacheKind::Editable, std::move(digest)}; }
    static WheelCache git(std::string digest, std::string sha) { return {WheelCacheKind::Git, std::move(digest), std::move(sha)}; }

    fs::path root() const;
    fs::path wheel_dir(const fs::path& package_name) const { return root() / package_name; }

private:
    WheelCache(WheelCacheKind k) : kind(k) {}
    WheelCache(WheelCacheKind k, std::string key_val) : kind(k), key(std::move(key_val)) {}
    WheelCache(WheelCacheKind k, std::string key_val, std::string sha_val) : kind(k), key(std::move(key_val)), sha(std::move(sha_val)) {}
};

// === CleanReporter ===
/// Callback interface for cache cleaning progress.

struct CleanReporter {
    virtual ~CleanReporter() = default;
    virtual void on_clean() {}
    virtual void on_complete() {}
};

// === Removal ===
/// Statistics from a cache removal operation.

struct Removal {
    uint64_t num_files = 0;
    uint64_t num_dirs = 0;
    uint64_t total_bytes = 0;

    Removal& operator+=(const Removal& o) {
        num_files += o.num_files;
        num_dirs += o.num_dirs;
        total_bytes += o.total_bytes;
        return *this;
    }
};

// === CachedByTimestamp ===
/// Wrapper carrying a timestamp alongside data.

template <typename Data>
struct CachedByTimestamp {
    Timestamp timestamp;
    Data data;
};

// === Cache ===
/// The main cache abstraction.

class Cache {
public:
    enum class Error {
        Ok = 0,
        Init,
        Absolute,
        Acquire,
    };

    static constexpr uint8_t ARCHIVE_VERSION = 0;

    /// Create a persistent cache at a given root.
    explicit Cache(fs::path root) : _root(std::move(root)), _refresh(Refresh::none()) {}

    /// Create a temporary cache.
    static Cache temp();

    Cache& with_refresh(Refresh r) { _refresh = r; return *this; }

    const fs::path& root() const { return _root; }
    const Refresh& refresh() const { return _refresh; }

    /// Bucket path
    fs::path bucket(CacheBucket bucket) const { return _root / to_str(bucket); }

    /// Shard and entry helpers
    CacheShard shard(CacheBucket bucket, const fs::path& dir) const {
        return CacheShard(this->bucket(bucket) / dir);
    }
    CacheEntry entry(CacheBucket bucket, const fs::path& dir, const fs::path& file) const {
        return CacheEntry(this->bucket(bucket) / dir, file);
    }

    /// Archive path
    fs::path archive(const ArchiveId& id) const { return bucket(CacheBucket::Archive) / id.str(); }

    /// Initialize cache scaffolding (CACHEDIR.TAG, .gitignore, etc.)
    void init();

    /// Check freshness
    Freshness freshness(const CacheEntry& entry, std::optional<std::string_view> package = std::nullopt) const;

    /// Whether a package must be revalidated
    bool must_revalidate_package(std::string_view package) const;

    /// Clear entire cache
    Removal clear(CleanReporter& reporter);

    /// Remove a specific package from cache
    Removal remove(std::string_view name, CleanReporter& reporter);

    /// Garbage collect dangling entries
    Removal prune(bool ci, CleanReporter& reporter);

    /// Persist a temp dir to the archive store
    ArchiveId persist(const fs::path& temp_dir, const fs::path& dest);

    /// Create an archive link (symlink on Unix, structured file on Windows)
    void create_link(const ArchiveId& id, const fs::path& dst);

    /// Resolve an archive link
    fs::path resolve_link(const fs::path& link_path) const;

    /// Is this a temporary (--no-cache) cache?
    bool is_temporary() const { return _temp_dir != nullptr; }

private:
    fs::path _root;
    Refresh _refresh;
    std::unique_ptr<class TempDir> _temp_dir;
    bool _is_locked = false;

    void create_base_files();
    std::unordered_map<fs::path, std::vector<fs::path>> find_archive_references() const;
};

// === Utility: rm -rf ===
Removal rm_rf(const fs::path& path);

} // namespace yv::cache
