#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <map>
#include <vector>
#include <optional>
#include <variant>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <algorithm>
#include <cctype>

namespace fs = std::filesystem;

namespace yv::cache_info {

// === Timestamp ===
// On Unix: ctime. On other platforms: mtime.

class Timestamp {
public:
    Timestamp() : _tp(std::chrono::system_clock::now()) {}
    explicit Timestamp(std::chrono::system_clock::time_point tp) : _tp(tp) {}

    static Timestamp from_path(const fs::path& path) {
        std::error_code ec;
        auto ftime = fs::last_write_time(path, ec);
        if (ec) throw fs::filesystem_error("from_path", ec);
        return Timestamp(file_time_to_tp(ftime));
    }

    static Timestamp from_metadata(const fs::directory_entry& entry) {
        std::error_code ec;
        auto ftime = entry.last_write_time(ec);
        if (ec) return Timestamp();
        return Timestamp(file_time_to_tp(ftime));
    }

    static Timestamp now() { return Timestamp(); }

    std::chrono::system_clock::time_point tp() const { return _tp; }

    bool operator<(const Timestamp& o) const { return _tp < o._tp; }
    bool operator<=(const Timestamp& o) const { return _tp <= o._tp; }
    bool operator>=(const Timestamp& o) const { return _tp >= o._tp; }
    bool operator==(const Timestamp& o) const = default;

private:
    static std::chrono::system_clock::time_point file_time_to_tp(fs::file_time_type ft) {
        return std::chrono::clock_cast<std::chrono::system_clock>(ft);
    }

    std::chrono::system_clock::time_point _tp;
};

// === Git types ===

/// A 40-char hex commit hash
struct Commit {
    std::string hash; // 40 hex chars
    bool valid() const { return hash.size() == 40 && std::ranges::all_of(hash, [](char c){ return std::isxdigit(static_cast<unsigned char>(c)); }); }
};

using Tags = std::map<std::string, std::string>; // tag->commit

// === DirectoryTimestamp ===

struct DirectoryTimestamp {
    std::variant<Timestamp, uint64_t> value; // Timestamp or Inode
};

// === CacheKey enum ===

enum class CacheKeyType {
    Path,
    File,
    Directory,
    Git,
    Environment
};

struct GitPattern {
    bool commit = true;
    bool tags = false;
};

struct CacheKeyEntry {
    CacheKeyType type;
    std::string file_or_path;        // for Path, File, Directory
    std::optional<GitPattern> git;   // for Git
    std::optional<std::string> env;  // for Environment
};

// === CacheInfo ===
// Metadata about a cache entry: when it was built, which commit, which env vars.

class CacheInfo {
public:
    CacheInfo() = default;

    static CacheInfo from_timestamp(Timestamp ts) {
        CacheInfo ci;
        ci._timestamp = ts;
        return ci;
    }

    static CacheInfo from_file(const fs::path& path) {
        CacheInfo ci;
        std::error_code ec;
        if (fs::exists(path, ec)) {
            ci._timestamp = Timestamp::from_path(path);
        }
        return ci;
    }

    static CacheInfo from_directory(const fs::path& dir);

    bool is_empty() const {
        return !_timestamp.has_value() && !_commit.has_value() &&
               _tags.empty() && _env.empty() && _directories.empty();
    }

    const std::optional<Timestamp>& timestamp() const { return _timestamp; }
    const std::optional<Commit>& commit() const { return _commit; }
    const Tags& tags() const { return _tags; }
    const std::map<std::string, std::optional<std::string>>& env() const { return _env; }
    const std::map<std::string, std::optional<DirectoryTimestamp>>& directories() const { return _directories; }

private:
    std::optional<Timestamp> _timestamp;
    std::optional<Commit> _commit;
    Tags _tags;
    std::map<std::string, std::optional<std::string>> _env;
    std::map<std::string, std::optional<DirectoryTimestamp>> _directories;
};

// === Git info reading (implementation in .cpp) ===

std::optional<Commit> read_commit_from_repository(const fs::path& dir);
std::optional<Tags> read_tags_from_repository(const fs::path& dir);

// === Glob clustering for efficient cache-key glob walks ===

struct GlobParts {
    fs::path base;
    fs::path pattern;
};

GlobParts split_glob(std::string_view pattern);
std::vector<std::pair<fs::path, std::vector<std::string>>> cluster_globs(const std::vector<std::string>& patterns);

} // namespace yv::cache_info
