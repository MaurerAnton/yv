#pragma once

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

namespace fs = std::filesystem;

namespace yv::cache_info {

// === Errors ===

class CacheInfoError : public std::runtime_error {
public:
    enum class Kind { PyprojectToml, Glob, Io };
    CacheInfoError(Kind kind, const std::string& msg)
        : std::runtime_error(msg), kind_(kind) {}
    Kind kind() const noexcept { return kind_; }
private:
    Kind kind_;
};

// === Timestamp ===
// On Unix: uses ctime (ctime + ctime_nsec) for conservative change detection (parity with uv-cache-info).
// On non-Unix: uses mtime.

class Timestamp {
public:
    Timestamp() : _tp(std::chrono::system_clock::now()) {}
    explicit Timestamp(std::chrono::system_clock::time_point tp) : _tp(tp) {}

    /// Nanosecond-precision Unix timestamp constructor (seconds + nanoseconds).
    static Timestamp from_unix_nanos(int64_t secs, int64_t nanos);

    static Timestamp from_path(const fs::path& path);
    static Timestamp from_metadata(const fs::directory_entry& entry);
    static Timestamp now() { return Timestamp(); }

    std::chrono::system_clock::time_point tp() const noexcept { return _tp; }
    int64_t unix_seconds() const;
    int64_t unix_nanoseconds_part() const;
    std::string to_rfc3339() const;

    static std::optional<Timestamp> from_rfc3339(std::string_view s);
    static std::optional<Timestamp> from_json_string(std::string_view s);

    bool operator<(const Timestamp& o) const { return _tp < o._tp; }
    bool operator>(const Timestamp& o) const { return _tp > o._tp; }
    bool operator<=(const Timestamp& o) const { return _tp <= o._tp; }
    bool operator>=(const Timestamp& o) const { return _tp >= o._tp; }
    bool operator==(const Timestamp& o) const = default;

private:
    static Timestamp from_native_file_time(fs::file_time_type ft) {
        return Timestamp(std::chrono::clock_cast<std::chrono::system_clock>(ft));
    }

    std::chrono::system_clock::time_point _tp;
};

// === Git types ===

/// A 40-char (SHA-1) or 64-char (SHA-256) hex commit hash.
struct Commit {
    std::string hash;

    bool valid() const {
        if (hash.size() != 40 && hash.size() != 64) return false;
        return std::ranges::all_of(hash, [](unsigned char c) {
            return std::isxdigit(c) != 0;
        });
    }

    bool operator==(const Commit&) const = default;
    bool operator<(const Commit& o) const { return hash < o.hash; }
};

using Tags = std::map<std::string, std::string>; // tag name -> commit hash

// === DirectoryTimestamp ===

struct DirectoryTimestamp {
    std::variant<Timestamp, uint64_t> value; // Timestamp or Inode

    bool operator==(const DirectoryTimestamp& o) const { return value == o.value; }
    bool operator<(const DirectoryTimestamp& o) const { return value < o.value; }
};

// === CacheKey specification (pyproject.toml [tool.uv] cache-keys) ===

enum class CacheKeyType {
    Path,
    File,
    Directory,
    Git,
    Environment,
};

struct GitPattern {
    bool is_bool = true;
    bool bool_value = false;
    std::optional<bool> commit;
    std::optional<bool> tags;

    static GitPattern Bool(bool v) {
        GitPattern p;
        p.is_bool = true;
        p.bool_value = v;
        return p;
    }
    static GitPattern Set(std::optional<bool> commit, std::optional<bool> tags) {
        GitPattern p;
        p.is_bool = false;
        p.commit = commit;
        p.tags = tags;
        return p;
    }

    bool operator==(const GitPattern&) const = default;
};

struct CacheKeyEntry {
    CacheKeyType type = CacheKeyType::Path;
    std::string file_or_path;        // for Path, File, Directory
    GitPattern git;                  // for Git
    std::optional<std::string> env;  // for Environment

    static CacheKeyEntry path(std::string p) {
        return CacheKeyEntry{CacheKeyType::Path, std::move(p), {}, std::nullopt};
    }
    static CacheKeyEntry file(std::string f) {
        return CacheKeyEntry{CacheKeyType::File, std::move(f), {}, std::nullopt};
    }
    static CacheKeyEntry dir(std::string d) {
        return CacheKeyEntry{CacheKeyType::Directory, std::move(d), {}, std::nullopt};
    }
    static CacheKeyEntry git_key(GitPattern g) {
        return CacheKeyEntry{CacheKeyType::Git, {}, std::move(g), std::nullopt};
    }
    static CacheKeyEntry env_key(std::string e) {
        return CacheKeyEntry{CacheKeyType::Environment, {}, {}, std::move(e)};
    }
};

/// Parse `[tool.uv] cache-keys = [...]` from a pyproject.toml string.
/// Throws CacheInfoError on malformed table/extra fields.
std::vector<CacheKeyEntry> parse_cache_keys_from_toml(std::string_view toml_content);

// === CacheInfo ===

/// Information used to determine whether a built distribution or cached metadata is up-to-date.
class CacheInfo {
public:
    CacheInfo() = default;

    static CacheInfo from_timestamp(Timestamp ts);
    static CacheInfo from_file(const fs::path& path);
    static CacheInfo from_directory(const fs::path& dir);

    /// Dispatch based on file or directory (throws CacheInfoError on I/O error).
    static CacheInfo from_path(const fs::path& path);

    bool is_empty() const {
        return !_timestamp.has_value() && !_commit.has_value() &&
               !_tags.has_value() && _env.empty() && _directories.empty();
    }

    const std::optional<Timestamp>& timestamp() const noexcept { return _timestamp; }
    const std::optional<Commit>& commit() const noexcept { return _commit; }
    const std::optional<Tags>& tags() const noexcept { return _tags; }
    const std::map<std::string, std::optional<std::string>>& env() const noexcept { return _env; }
    const std::map<std::string, std::optional<DirectoryTimestamp>>& directories() const noexcept {
        return _directories;
    }

    /// Compare two CacheInfo values to see if `self` (cached) is stale relative to `current`.
    /// Returns true if timestamp, commit, tags, env, or directories differ.
    bool is_stale_compared_to(const CacheInfo& current) const;

    /// JSON (de)serialization using kebab-case keys matching upstream serde field names.
    nlohmann::json to_json() const;
    static CacheInfo from_json(const nlohmann::json& j);
    static CacheInfo from_json_str(std::string_view s);

    /// TOML serialization for cache metadata files.
    std::string to_toml() const;

    bool operator==(const CacheInfo&) const = default;

private:
    std::optional<Timestamp> _timestamp;
    std::optional<Commit> _commit;
    std::optional<Tags> _tags;
    std::map<std::string, std::optional<std::string>> _env;
    std::map<std::string, std::optional<DirectoryTimestamp>> _directories;
};

/// Configuration for computing staleness of a path against a cached CacheInfo.
struct CacheInfoConfig {
    std::optional<CacheInfo> cached;
    const std::vector<CacheKeyEntry>* explicit_cache_keys = nullptr;
};

struct StalenessResult {
    CacheInfo current;
    bool stale = true;
};

/// Compute current CacheInfo for `path` and compare against `config.cached` for staleness.
StalenessResult compute_staleness(const fs::path& path, const CacheInfoConfig& config);

// === Git info reading (full parity with uv-cache-info/src/git_info.rs) ===

std::optional<Commit> read_commit_from_repository(const fs::path& dir);
std::optional<Tags> read_tags_from_repository(const fs::path& dir);

// === Glob splitting & clustering (parity with uv-cache-info/src/glob.rs) ===

struct GlobParts {
    fs::path base;
    fs::path pattern;

    bool operator==(const GlobParts&) const = default;
};

GlobParts split_glob(std::string_view pattern);
std::vector<std::pair<fs::path, std::vector<std::string>>> cluster_globs(
    const std::vector<std::string>& patterns);

} // namespace yv::cache_info
