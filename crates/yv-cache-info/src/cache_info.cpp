#include "yv/cache_info.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <fcntl.h>
#include <fnmatch.h>
#include <iomanip>
#include <linux/stat.h>
#include <map>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <toml.hpp>
#include <unistd.h>

namespace yv::cache_info {

// ============================================================================
// Timestamp implementation
// ============================================================================

Timestamp Timestamp::from_unix_nanos(int64_t secs, int64_t nanos) {
    auto dur = std::chrono::seconds(secs) + std::chrono::nanoseconds(nanos);
    return Timestamp(std::chrono::system_clock::time_point(dur));
}

Timestamp Timestamp::from_path(const fs::path& path) {
#ifdef __unix__
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        throw CacheInfoError(CacheInfoError::Kind::Io,
                             "Failed to read metadata for `" + path.string() + "`");
    }
    // On Unix, upstream uses ctime (st_ctim) for conservative modification detection.
    return Timestamp::from_unix_nanos(
        static_cast<int64_t>(st.st_ctim.tv_sec),
        static_cast<int64_t>(st.st_ctim.tv_nsec));
#else
    std::error_code ec;
    auto ftime = fs::last_write_time(path, ec);
    if (ec) {
        throw CacheInfoError(CacheInfoError::Kind::Io,
                             "Failed to read metadata for `" + path.string() + "`");
    }
    return from_native_file_time(ftime);
#endif
}

Timestamp Timestamp::from_metadata(const fs::directory_entry& entry) {
#ifdef __unix__
    struct stat st{};
    if (::stat(entry.path().c_str(), &st) == 0) {
        return Timestamp::from_unix_nanos(
            static_cast<int64_t>(st.st_ctim.tv_sec),
            static_cast<int64_t>(st.st_ctim.tv_nsec));
    }
#endif
    std::error_code ec;
    auto ftime = entry.last_write_time(ec);
    if (ec) return Timestamp();
    return from_native_file_time(ftime);
}

int64_t Timestamp::unix_seconds() const {
    return std::chrono::duration_cast<std::chrono::seconds>(_tp.time_since_epoch()).count();
}

int64_t Timestamp::unix_nanoseconds_part() const {
    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(_tp.time_since_epoch()).count();
    int64_t rem = ns % 1000000000LL;
    return rem < 0 ? rem + 1000000000LL : rem;
}

std::string Timestamp::to_rfc3339() const {
    using namespace std::chrono;
    auto secs = floor<seconds>(_tp);
    auto nanos = duration_cast<nanoseconds>(_tp - secs).count();
    if (nanos < 0) nanos += 1000000000LL;

    std::time_t tt = system_clock::to_time_t(secs);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &tt);
#else
    gmtime_r(&tt, &utc);
#endif

    char buf[64];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d",
                  utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
                  utc.tm_hour, utc.tm_min, utc.tm_sec);
    std::string out(buf);
    if (nanos != 0) {
        char frac[16];
        std::snprintf(frac, sizeof(frac), ".%09lld", static_cast<long long>(nanos));
        std::string f(frac);
        while (!f.empty() && f.back() == '0') f.pop_back();
        out += f;
    }
    out += 'Z';
    return out;
}

std::optional<Timestamp> Timestamp::from_rfc3339(std::string_view s) {
    // Parse YYYY-MM-DDTHH:MM:SS[.frac]Z
    if (s.size() < 20) return std::nullopt;
    int year = 0, mon = 0, day = 0, hour = 0, min = 0, sec = 0;
    if (std::sscanf(std::string(s).c_str(), "%4d-%2d-%2dT%2d:%2d:%2d",
                    &year, &mon, &day, &hour, &min, &sec) != 6) {
        return std::nullopt;
    }
    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = mon - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = min;
    tm.tm_sec = sec;
    time_t tt = timegm(&tm);
    int64_t nanos = 0;
    std::size_t dot = s.find('.');
    if (dot != std::string_view::npos && dot + 1 < s.size()) {
        std::size_t idx = dot + 1;
        int64_t scale = 100000000;
        while (idx < s.size() && std::isdigit(static_cast<unsigned char>(s[idx]))) {
            nanos += (s[idx] - '0') * scale;
            scale /= 10;
            if (scale == 0) break;
            ++idx;
        }
    }
    return Timestamp(std::chrono::system_clock::from_time_t(tt) + std::chrono::nanoseconds(nanos));
}

std::optional<Timestamp> Timestamp::from_json_string(std::string_view s) {
    // Support both RFC3339 string and numeric unix timestamp string/seconds
    auto rfc = from_rfc3339(s);
    if (rfc.has_value()) return rfc;
    // Try pure integer seconds
    try {
        std::string str(s);
        std::size_t pos = 0;
        int64_t secs = std::stoll(str, &pos);
        if (pos == str.size()) {
            return Timestamp::from_unix_nanos(secs, 0);
        }
    } catch (...) {}
    return std::nullopt;
}

// ============================================================================
// CacheInfo implementation
// ============================================================================

CacheInfo CacheInfo::from_timestamp(Timestamp ts) {
    CacheInfo ci;
    ci._timestamp = ts;
    return ci;
}

CacheInfo CacheInfo::from_file(const fs::path& path) {
    CacheInfo ci;
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        throw CacheInfoError(CacheInfoError::Kind::Io,
                             "Failed to read metadata for `" + path.string() + "`");
    }
    ci._timestamp = Timestamp::from_path(path);
    return ci;
}

CacheInfo CacheInfo::from_path(const fs::path& path) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        throw CacheInfoError(CacheInfoError::Kind::Io,
                             "Failed to read metadata for `" + path.string() + "`");
    }
    if (S_ISREG(st.st_mode)) {
        return from_file(path);
    }
    return from_directory(path);
}

// ── Helpers for glob matching within a directory ──────────────────────────

namespace {

bool is_glob_char(char c) {
    return c == '*' || c == '?' || c == '[' || c == '{' || c == ']' || c == '}';
}

bool has_glob_chars(std::string_view s) {
    for (char c : s) {
        if (is_glob_char(c)) return true;
    }
    return false;
}

/// Expand simple `{a,b,c}` brace alternations into flat patterns.
std::vector<std::string> expand_braces(std::string_view pattern) {
    auto open = pattern.find('{');
    if (open == std::string_view::npos) return {std::string(pattern)};
    // Find matching '}'
    int depth = 0;
    std::size_t close = std::string_view::npos;
    for (std::size_t i = open; i < pattern.size(); ++i) {
        if (pattern[i] == '{') ++depth;
        else if (pattern[i] == '}') {
            --depth;
            if (depth == 0) {
                close = i;
                break;
            }
        }
    }
    if (close == std::string_view::npos) return {std::string(pattern)};

    std::string_view prefix = pattern.substr(0, open);
    std::string_view inner = pattern.substr(open + 1, close - open - 1);
    std::string_view suffix = pattern.substr(close + 1);

    std::vector<std::string> result;
    std::size_t pos = 0;
    depth = 0;
    for (std::size_t i = 0; i <= inner.size(); ++i) {
        if (i == inner.size() || (inner[i] == ',' && depth == 0)) {
            std::string combined = std::string(prefix) + std::string(inner.substr(pos, i - pos)) +
                                   std::string(suffix);
            for (auto& exp : expand_braces(combined)) {
                result.push_back(std::move(exp));
            }
            pos = i + 1;
        } else if (inner[i] == '{') {
            ++depth;
        } else if (inner[i] == '}') {
            --depth;
        }
    }
    return result;
}

bool glob_segment_matches(std::string_view pattern, std::string_view text) {
    for (const auto& exp : expand_braces(pattern)) {
        if (::fnmatch(exp.c_str(), std::string(text).c_str(), FNM_PATHNAME) == 0) {
            return true;
        }
    }
    return false;
}

bool path_matches_glob(std::string_view pattern, std::string_view rel_path) {
    // Split into path components and match component by component, supporting `**`.
    std::vector<std::string_view> pat_parts;
    {
        std::size_t pos = 0;
        while (pos < pattern.size()) {
            if (pattern[pos] == '/') { ++pos; continue; }
            auto slash = pattern.find('/', pos);
            if (slash == std::string_view::npos) {
                pat_parts.push_back(pattern.substr(pos));
                break;
            }
            pat_parts.push_back(pattern.substr(pos, slash - pos));
            pos = slash + 1;
        }
    }
    std::vector<std::string_view> path_parts;
    {
        std::size_t pos = 0;
        while (pos < rel_path.size()) {
            if (rel_path[pos] == '/') { ++pos; continue; }
            auto slash = rel_path.find('/', pos);
            if (slash == std::string_view::npos) {
                path_parts.push_back(rel_path.substr(pos));
                break;
            }
            path_parts.push_back(rel_path.substr(pos, slash - pos));
            pos = slash + 1;
        }
    }

    // DP matching with `**` support.
    std::size_t np = pat_parts.size();
    std::size_t nt = path_parts.size();
    std::vector<std::vector<bool>> dp(np + 1, std::vector<bool>(nt + 1, false));
    dp[0][0] = true;
    for (std::size_t i = 1; i <= np; ++i) {
        if (pat_parts[i - 1] == "**") dp[i][0] = dp[i - 1][0];
    }
    for (std::size_t i = 1; i <= np; ++i) {
        for (std::size_t j = 1; j <= nt; ++j) {
            if (pat_parts[i - 1] == "**") {
                dp[i][j] = dp[i - 1][j] || dp[i][j - 1];
            } else {
                dp[i][j] = dp[i - 1][j - 1] &&
                           glob_segment_matches(pat_parts[i - 1], path_parts[j - 1]);
            }
        }
    }
    return dp[np][nt];
}

} // namespace

CacheInfo CacheInfo::from_directory(const fs::path& dir) {
    CacheInfo ci;

    // Read cache-keys from pyproject.toml if present.
    std::vector<CacheKeyEntry> cache_keys;
    auto pyproject_path = dir / "pyproject.toml";
    std::error_code ec;
    if (fs::exists(pyproject_path, ec) && fs::is_regular_file(pyproject_path, ec)) {
        std::ifstream pf(pyproject_path, std::ios::binary);
        if (pf) {
            std::string contents((std::istreambuf_iterator<char>(pf)),
                                 std::istreambuf_iterator<char>());
            if (!contents.empty()) {
                try {
                    cache_keys = parse_cache_keys_from_toml(contents);
                } catch (const CacheInfoError& e) {
                    if (e.kind() == CacheInfoError::Kind::PyprojectToml) {
                        throw;
                    }
                }
            }
        }
    }

    // Default cache keys if none configured.
    if (cache_keys.empty()) {
        cache_keys = {
            CacheKeyEntry::path("pyproject.toml"),
            CacheKeyEntry::path("setup.py"),
            CacheKeyEntry::path("setup.cfg"),
            CacheKeyEntry::dir("src"),
        };
    }

    std::optional<std::pair<fs::path, Timestamp>> last_changed;
    std::vector<std::string> globs;

    for (const auto& ck : cache_keys) {
        switch (ck.type) {
            case CacheKeyType::Path:
            case CacheKeyType::File: {
                if (has_glob_chars(ck.file_or_path)) {
                    globs.push_back(ck.file_or_path);
                    break;
                }
                auto path = dir / ck.file_or_path;
                std::error_code fec;
                if (!fs::exists(path, fec)) break;
                if (!fs::is_regular_file(path, fec)) break;
                auto ts = Timestamp::from_path(path);
                if (!last_changed || last_changed->second < ts) {
                    last_changed = {path, ts};
                }
                break;
            }
            case CacheKeyType::Directory: {
                auto path = dir / ck.file_or_path;
                std::error_code fec;
                if (!fs::exists(path, fec) || !fs::is_directory(path, fec)) {
                    ci._directories[ck.file_or_path] = std::nullopt;
                    break;
                }
                struct stat st{};
                if (::stat(path.c_str(), &st) == 0) {
#ifdef __linux__
                    struct statx stx{};
                    if (::statx(AT_FDCWD, path.c_str(), AT_SYMLINK_NOFOLLOW, STATX_BTIME, &stx) == 0 &&
                        (stx.stx_mask & STATX_BTIME)) {
                        Timestamp btime = Timestamp::from_unix_nanos(
                            static_cast<int64_t>(stx.stx_btime.tv_sec),
                            static_cast<int64_t>(stx.stx_btime.tv_nsec));
                        ci._directories[ck.file_or_path] = DirectoryTimestamp{btime};
                        break;
                    }
#endif
                    ci._directories[ck.file_or_path] =
                        DirectoryTimestamp{static_cast<uint64_t>(st.st_ino)};
                } else {
                    ci._directories[ck.file_or_path] = std::nullopt;
                }
                break;
            }
            case CacheKeyType::Git: {
                bool want_commit = ck.git.is_bool ? ck.git.bool_value : ck.git.commit.value_or(false);
                bool want_tags = ck.git.is_bool ? false : ck.git.tags.value_or(false);
                if (want_commit) {
                    if (auto commit = read_commit_from_repository(dir)) {
                        ci._commit = *commit;
                    }
                }
                if (want_tags) {
                    if (auto tags = read_tags_from_repository(dir)) {
                        ci._tags = *tags;
                    }
                }
                break;
            }
            case CacheKeyType::Environment: {
                if (ck.env.has_value()) {
                    const char* val = std::getenv(ck.env->c_str());
                    ci._env[*ck.env] = (val != nullptr)
                        ? std::optional<std::string>(val)
                        : std::nullopt;
                }
                break;
            }
        }
    }

    // Process glob patterns clustered by LCP prefix.
    if (!globs.empty()) {
        auto clusters = cluster_globs(globs);
        for (const auto& [glob_base, glob_patterns] : clusters) {
            fs::path walk_root = glob_base.empty() ? dir : (dir / glob_base);
            std::error_code wec;
            if (!fs::exists(walk_root, wec) || !fs::is_directory(walk_root, wec)) {
                continue;
            }
            // Walk directory tree without following symlinks (symlinks resolved on leaf).
            std::vector<fs::path> entries_paths;
            fs::recursive_directory_iterator it(
                walk_root,
                fs::directory_options::skip_permission_denied,
                wec);
            fs::recursive_directory_iterator end;
            for (; it != end && !wec; it.increment(wec)) {
                entries_paths.push_back(it->path());
            }
            for (const auto& entry_path : entries_paths) {
                std::error_code rel_ec;
                auto rel = fs::relative(entry_path, walk_root, rel_ec);
                if (rel_ec) continue;
                std::string rel_str = rel.generic_string();

                bool matched = false;
                for (const auto& pat : glob_patterns) {
                    if (path_matches_glob(pat, rel_str)) {
                        matched = true;
                        break;
                    }
                }
                if (!matched) continue;

                // Resolve symlink leaf; skip if symlink to directory.
                struct stat lst{};
                if (::lstat(entry_path.c_str(), &lst) != 0) continue;
                if (S_ISLNK(lst.st_mode)) {
                    struct stat st{};
                    if (::stat(entry_path.c_str(), &st) != 0) continue;
                    if (!S_ISREG(st.st_mode)) continue;
                } else if (!S_ISREG(lst.st_mode)) {
                    continue;
                }

                try {
                    auto ts = Timestamp::from_path(entry_path);
                    if (!last_changed || last_changed->second < ts) {
                        last_changed = {entry_path, ts};
                    }
                } catch (...) {}
            }
        }
    }

    if (last_changed.has_value()) {
        ci._timestamp = last_changed->second;
    }

    return ci;
}

bool CacheInfo::is_stale_compared_to(const CacheInfo& current) const {
    if (_timestamp.has_value() != current._timestamp.has_value()) return true;
    if (_timestamp.has_value() && *(_timestamp) != *current._timestamp) return true;

    if (_commit != current._commit) return true;
    if (_tags != current._tags) return true;
    if (_env != current._env) return true;
    if (_directories != current._directories) return true;
    return false;
}

StalenessResult compute_staleness(const fs::path& path, const CacheInfoConfig& config) {
    StalenessResult result;
    result.current = CacheInfo::from_path(path);
    if (!config.cached.has_value()) {
        result.stale = true;
    } else {
        result.stale = config.cached->is_stale_compared_to(result.current);
    }
    return result;
}

// ============================================================================
// pyproject.toml cache-keys parsing (via toml11)
// ============================================================================

std::vector<CacheKeyEntry> parse_cache_keys_from_toml(std::string_view toml_content) {
    std::vector<CacheKeyEntry> result;
    ::toml::value root;
    try {
        root = ::toml::parse_str(std::string(toml_content));
    } catch (const std::exception& e) {
        throw CacheInfoError(CacheInfoError::Kind::PyprojectToml,
                             std::string("Failed to parse cache keys in `pyproject.toml`: ") + e.what());
    }

    if (!root.is_table()) return result;
    const auto& tbl = root.as_table();

    auto tool_it = tbl.find("tool");
    if (tool_it == tbl.end() || !tool_it->second.is_table()) return result;
    const auto& tool = tool_it->second.as_table();

    auto uv_it = tool.find("uv");
    if (uv_it == tool.end() || !uv_it->second.is_table()) return result;
    const auto& uv = uv_it->second.as_table();

    auto ck_it = uv.find("cache-keys");
    if (ck_it == uv.end()) return result;
    if (!ck_it->second.is_array()) {
        throw CacheInfoError(CacheInfoError::Kind::PyprojectToml,
                             "Failed to parse cache keys in `pyproject.toml`: `cache-keys` must be an array");
    }

    for (const auto& item : ck_it->second.as_array()) {
        if (item.is_string()) {
            result.push_back(CacheKeyEntry::path(item.as_string()));
            continue;
        }
        if (!item.is_table()) {
            throw CacheInfoError(CacheInfoError::Kind::PyprojectToml,
                                 "Failed to parse cache keys in `pyproject.toml`: expected a path or a cache key table");
        }
        const auto& m = item.as_table();
        if (m.empty()) {
            throw CacheInfoError(CacheInfoError::Kind::PyprojectToml,
                                 "Failed to parse cache keys in `pyproject.toml`: empty cache key table");
        }
        if (m.size() > 1) {
            throw CacheInfoError(CacheInfoError::Kind::PyprojectToml,
                                 "Failed to parse cache keys in `pyproject.toml`: extra cache key field");
        }
        const auto& [key, val] = *m.begin();
        if (key == "file") {
            if (!val.is_string()) {
                throw CacheInfoError(CacheInfoError::Kind::PyprojectToml,
                                     "Failed to parse cache keys in `pyproject.toml`: `file` must be a string");
            }
            result.push_back(CacheKeyEntry::file(val.as_string()));
        } else if (key == "dir") {
            if (!val.is_string()) {
                throw CacheInfoError(CacheInfoError::Kind::PyprojectToml,
                                     "Failed to parse cache keys in `pyproject.toml`: `dir` must be a string");
            }
            result.push_back(CacheKeyEntry::dir(val.as_string()));
        } else if (key == "git") {
            if (val.is_boolean()) {
                result.push_back(CacheKeyEntry::git_key(GitPattern::Bool(val.as_boolean())));
            } else if (val.is_table()) {
                std::optional<bool> commit;
                std::optional<bool> tags;
                for (const auto& [gk, gv] : val.as_table()) {
                    if (gk == "commit" && gv.is_boolean()) {
                        commit = gv.as_boolean();
                    } else if (gk == "tags" && gv.is_boolean()) {
                        tags = gv.as_boolean();
                    } else {
                        throw CacheInfoError(CacheInfoError::Kind::PyprojectToml,
                                             "Failed to parse cache keys in `pyproject.toml`: invalid git cache key field `" + gk + "`");
                    }
                }
                result.push_back(CacheKeyEntry::git_key(GitPattern::Set(commit, tags)));
            } else {
                throw CacheInfoError(CacheInfoError::Kind::PyprojectToml,
                                     "Failed to parse cache keys in `pyproject.toml`: `git` must be boolean or table");
            }
        } else if (key == "env") {
            if (!val.is_string()) {
                throw CacheInfoError(CacheInfoError::Kind::PyprojectToml,
                                     "Failed to parse cache keys in `pyproject.toml`: `env` must be a string");
            }
            result.push_back(CacheKeyEntry::env_key(val.as_string()));
        } else {
            throw CacheInfoError(CacheInfoError::Kind::PyprojectToml,
                                 "Failed to parse cache keys in `pyproject.toml`: unknown cache key field `" + key + "`");
        }
    }

    return result;
}

// ============================================================================
// JSON / TOML serialization
// ============================================================================

nlohmann::json CacheInfo::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    if (_timestamp.has_value()) {
        j["timestamp"] = _timestamp->to_rfc3339();
    }
    if (_commit.has_value()) {
        j["commit"] = _commit->hash;
    }
    if (_tags.has_value()) {
        nlohmann::json t = nlohmann::json::object();
        for (const auto& [k, v] : *_tags) t[k] = v;
        j["tags"] = std::move(t);
    }
    if (!_env.empty()) {
        nlohmann::json e = nlohmann::json::object();
        for (const auto& [k, v] : _env) {
            if (v.has_value()) e[k] = *v;
            else e[k] = nullptr;
        }
        j["env"] = std::move(e);
    }
    if (!_directories.empty()) {
        nlohmann::json d = nlohmann::json::object();
        for (const auto& [k, v] : _directories) {
            if (!v.has_value()) {
                d[k] = nullptr;
            } else if (std::holds_alternative<Timestamp>(v->value)) {
                d[k] = std::get<Timestamp>(v->value).to_rfc3339();
            } else {
                d[k] = std::get<uint64_t>(v->value);
            }
        }
        j["directories"] = std::move(d);
    }
    return j;
}

CacheInfo CacheInfo::from_json(const nlohmann::json& j) {
    CacheInfo ci;
    if (!j.is_object()) return ci;
    if (auto it = j.find("timestamp"); it != j.end() && !it->is_null()) {
        if (it->is_string()) {
            ci._timestamp = Timestamp::from_json_string(it->get<std::string>());
        } else if (it->is_number_integer()) {
            ci._timestamp = Timestamp::from_unix_nanos(it->get<int64_t>(), 0);
        }
    }
    if (auto it = j.find("commit"); it != j.end() && !it->is_null()) {
        if (it->is_string()) {
            Commit c;
            c.hash = it->get<std::string>();
            ci._commit = std::move(c);
        }
    }
    if (auto it = j.find("tags"); it != j.end() && it->is_object()) {
        Tags tags;
        for (auto iter = it->begin(); iter != it->end(); ++iter) {
            if (iter.value().is_string()) {
                tags[iter.key()] = iter.value().get<std::string>();
            }
        }
        ci._tags = std::move(tags);
    }
    if (auto it = j.find("env"); it != j.end() && it->is_object()) {
        for (auto iter = it->begin(); iter != it->end(); ++iter) {
            if (iter.value().is_string()) {
                ci._env[iter.key()] = iter.value().get<std::string>();
            } else {
                ci._env[iter.key()] = std::nullopt;
            }
        }
    }
    if (auto it = j.find("directories"); it != j.end() && it->is_object()) {
        for (auto iter = it->begin(); iter != it->end(); ++iter) {
            if (iter.value().is_null()) {
                ci._directories[iter.key()] = std::nullopt;
            } else if (iter.value().is_string()) {
                if (auto ts = Timestamp::from_json_string(iter.value().get<std::string>())) {
                    ci._directories[iter.key()] = DirectoryTimestamp{*ts};
                }
            } else if (iter.value().is_number_unsigned()) {
                ci._directories[iter.key()] = DirectoryTimestamp{iter.value().get<uint64_t>()};
            } else if (iter.value().is_number_integer()) {
                ci._directories[iter.key()] = DirectoryTimestamp{static_cast<uint64_t>(iter.value().get<int64_t>())};
            }
        }
    }
    return ci;
}

CacheInfo CacheInfo::from_json_str(std::string_view s) {
    return from_json(nlohmann::json::parse(s));
}

std::string CacheInfo::to_toml() const {
    std::ostringstream out;
    if (_timestamp.has_value()) {
        out << "timestamp = \"" << _timestamp->to_rfc3339() << "\"\n";
    }
    if (_commit.has_value()) {
        out << "commit = \"" << _commit->hash << "\"\n";
    }
    if (_tags.has_value()) {
        out << "\n[tags]\n";
        for (const auto& [k, v] : *_tags) {
            out << "\"" << k << "\" = \"" << v << "\"\n";
        }
    }
    if (!_env.empty()) {
        out << "\n[env]\n";
        for (const auto& [k, v] : _env) {
            if (v.has_value()) {
                out << "\"" << k << "\" = \"" << *v << "\"\n";
            }
        }
    }
    if (!_directories.empty()) {
        out << "\n[directories]\n";
        for (const auto& [k, v] : _directories) {
            if (!v.has_value()) continue;
            if (std::holds_alternative<Timestamp>(v->value)) {
                out << "\"" << k << "\" = \"" << std::get<Timestamp>(v->value).to_rfc3339() << "\"\n";
            } else {
                out << "\"" << k << "\" = " << std::get<uint64_t>(v->value) << "\n";
            }
        }
    }
    return out.str();
}

// ============================================================================
// Git info reading (uv-cache-info/src/git_info.rs)
// ============================================================================

namespace {

bool is_valid_commit_hex(std::string_view s) {
    if (s.size() != 40 && s.size() != 64) return false;
    for (char c : s) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    }
    return true;
}

std::optional<fs::path> find_git_repo_root(const fs::path& start) {
    std::error_code ec;
    fs::path p = fs::absolute(start, ec);
    if (ec) return std::nullopt;
    while (true) {
        if (fs::exists(p / ".git", ec)) return p;
        if (!p.has_parent_path()) break;
        auto parent = p.parent_path();
        if (parent == p) break;
        p = parent;
    }
    return std::nullopt;
}

std::optional<fs::path> read_git_dir(const fs::path& dot_git) {
    std::error_code ec;
    if (fs::is_directory(dot_git, ec)) return dot_git;
    if (!fs::is_regular_file(dot_git, ec)) return std::nullopt;
    std::ifstream f(dot_git);
    std::string line;
    if (!std::getline(f, line)) return std::nullopt;
    constexpr std::string_view kPrefix = "gitdir:";
    if (!line.starts_with(kPrefix)) return std::nullopt;
    std::string rel = line.substr(kPrefix.size());
    while (!rel.empty() && std::isspace(static_cast<unsigned char>(rel.front()))) rel.erase(rel.begin());
    while (!rel.empty() && std::isspace(static_cast<unsigned char>(rel.back()))) rel.pop_back();
    fs::path p(rel);
    if (p.is_absolute()) return p;
    if (!dot_git.has_parent_path()) return p;
    return dot_git.parent_path() / p;
}

fs::path read_common_dir(const fs::path& git_dir) {
    std::ifstream f(git_dir / "commondir");
    if (!f) return git_dir;
    std::string line;
    if (!std::getline(f, line)) return git_dir;
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.erase(line.begin());
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
    if (line.empty()) return git_dir;
    fs::path p(line);
    if (p.is_absolute()) return p;
    return git_dir / p;
}

std::optional<std::string> read_ref_file(const fs::path& path) {
    std::ifstream f(path);
    if (!f) return std::nullopt;
    std::string line;
    if (!std::getline(f, line)) return std::nullopt;
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
    if (!is_valid_commit_hex(line)) return std::nullopt;
    return line;
}

std::map<std::string, std::string> read_packed_refs(const fs::path& git_dir) {
    std::map<std::string, std::string> refs;
    std::ifstream f(git_dir / "packed-refs");
    if (!f) return refs;
    std::string line;
    while (std::getline(f, line)) {
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.erase(line.begin());
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == '^') continue;
        auto space = line.find(' ');
        if (space == std::string::npos) continue;
        std::string commit = line.substr(0, space);
        std::string ref = line.substr(space + 1);
        if (is_valid_commit_hex(commit)) {
            refs[ref] = commit;
        }
    }
    return refs;
}

struct GitRepoDirs {
    fs::path git_dir;
    fs::path common_dir;
};

std::optional<GitRepoDirs> find_git_repo(const fs::path& dir) {
    auto root = find_git_repo_root(dir);
    if (!root) return std::nullopt;
    auto git_dir = read_git_dir(*root / ".git");
    if (!git_dir) return std::nullopt;
    auto common_dir = read_common_dir(*git_dir);
    return GitRepoDirs{*git_dir, common_dir};
}

} // namespace

std::optional<Commit> read_commit_from_repository(const fs::path& dir) {
    auto repo = find_git_repo(dir);
    if (!repo) return std::nullopt;

    std::ifstream head_f(repo->git_dir / "HEAD");
    if (!head_f) return std::nullopt;
    std::string line;
    if (!std::getline(head_f, line)) return std::nullopt;
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();

    std::string commit;
    if (line.starts_with("ref:")) {
        std::string git_ref = line.substr(4);
        while (!git_ref.empty() && std::isspace(static_cast<unsigned char>(git_ref.front()))) git_ref.erase(git_ref.begin());
        while (!git_ref.empty() && std::isspace(static_cast<unsigned char>(git_ref.back()))) git_ref.pop_back();
        if (auto c = read_ref_file(repo->git_dir / git_ref)) {
            commit = *c;
        } else if (auto c2 = read_ref_file(repo->common_dir / git_ref)) {
            commit = *c2;
        } else {
            auto packed = read_packed_refs(repo->common_dir);
            auto it = packed.find(git_ref);
            if (it != packed.end()) commit = it->second;
        }
    } else {
        commit = line;
    }

    if (!is_valid_commit_hex(commit)) return std::nullopt;
    Commit result;
    result.hash = std::move(commit);
    return result;
}

std::optional<Tags> read_tags_from_repository(const fs::path& dir) {
    auto repo = find_git_repo(dir);
    if (!repo) return std::nullopt;

    Tags tags;

    // 1. Packed refs
    auto packed = read_packed_refs(repo->common_dir);
    constexpr std::string_view kTagPrefix = "refs/tags/";
    for (const auto& [ref, commit] : packed) {
        if (ref.starts_with(kTagPrefix)) {
            tags[ref.substr(kTagPrefix.size())] = commit;
        }
    }

    // 2. Loose refs under common_dir/refs/tags/
    auto tags_dir = repo->common_dir / "refs" / "tags";
    std::error_code ec;
    if (fs::exists(tags_dir, ec) && fs::is_directory(tags_dir, ec)) {
        for (auto it = fs::recursive_directory_iterator(tags_dir, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (!it->is_regular_file(ec)) continue;
            auto rel = fs::relative(it->path(), tags_dir, ec);
            if (ec) continue;
            if (auto commit = read_ref_file(it->path())) {
                tags[rel.generic_string()] = *commit;
            }
        }
    }

    return tags;
}

// ============================================================================
// Glob splitting & LCP clustering (uv-cache-info/src/glob.rs)
// ============================================================================

namespace {

/// Check if a path component looks like a glob pattern.
bool is_glob_like_component(const fs::path& part) {
    std::string s = part.string();
    return s.find_first_of("*{}?[]") != std::string::npos;
}

struct TrieNode {
    std::map<fs::path, std::unique_ptr<TrieNode>> children;
    std::vector<fs::path> patterns;

    void insert(std::vector<fs::path>::const_iterator it,
                std::vector<fs::path>::const_iterator end,
                const fs::path& pattern) {
        if (it != end) {
            auto& child = children[*it];
            if (!child) child = std::make_unique<TrieNode>();
            child->insert(it + 1, end, pattern);
        } else {
            patterns.push_back(pattern);
        }
    }

    void collect_patterns(const fs::path& pattern_prefix,
                          const fs::path& group_prefix,
                          std::vector<fs::path>& out_patterns,
                          std::vector<std::pair<fs::path, std::vector<fs::path>>>& groups) const {
        for (const auto& pat : patterns) {
            out_patterns.push_back(pattern_prefix.empty() ? pat : pattern_prefix / pat);
        }
        for (const auto& [part, child] : children) {
            std::string ps = part.string();
            bool is_normal = !ps.empty() && ps != "/" && ps != "." && ps != "..";
            if (is_normal) {
                fs::path new_pat = pattern_prefix.empty() ? part : pattern_prefix / part;
                fs::path new_grp = group_prefix.empty() ? part : group_prefix / part;
                child->collect_patterns(new_pat, new_grp, out_patterns, groups);
            } else {
                fs::path new_grp = group_prefix / part;
                child->collect_groups(new_grp, groups);
            }
        }
    }

    void collect_groups(const fs::path& prefix,
                        std::vector<std::pair<fs::path, std::vector<fs::path>>>& groups) const {
        if (patterns.empty()) {
            for (const auto& [part, child] : children) {
                child->collect_groups(prefix.empty() ? part : prefix / part, groups);
            }
        } else {
            std::vector<fs::path> group;
            collect_patterns(fs::path{}, prefix, group, groups);
            groups.emplace_back(prefix, std::move(group));
        }
    }
};

std::vector<fs::path> split_path_components(const fs::path& p) {
    std::vector<fs::path> comps;
    for (const auto& part : p) {
        std::string s = part.string();
        if (s == ".") continue; // skip CurDir like Rust's last != Component::CurDir
        comps.push_back(part);
    }
    return comps;
}

} // namespace

GlobParts split_glob(std::string_view pattern_str) {
    GlobParts glob;
    if (pattern_str.empty()) return glob;

    fs::path p(pattern_str);
    bool globbing = false;
    std::optional<fs::path> last;

    for (const auto& part : p) {
        std::string ps = part.string();
        if (ps.empty() || ps == ".") continue;
        if (last.has_value()) {
            std::string ls = last->string();
            if (!ls.empty() && ls != ".") {
                if (globbing) {
                    glob.pattern /= *last;
                } else {
                    glob.base /= *last;
                }
            }
        }
        if (!globbing) {
            globbing = is_glob_like_component(part);
        }
        last = part;
    }

    if (last.has_value()) {
        std::string ls = last->string();
        if (ls.empty() || ls == ".") {
            // Root slash or current dir
            if (globbing) glob.pattern /= *last;
            else glob.base /= *last;
        } else if (globbing || (ls != ".." && ls != "/")) {
            glob.pattern /= *last;
        } else {
            glob.base /= *last;
        }
    }

    return glob;
}

std::vector<std::pair<fs::path, std::vector<std::string>>> cluster_globs(
    const std::vector<std::string>& patterns) {
    if (patterns.empty()) return {};

    struct SplitGlob {
        fs::path base;
        fs::path pattern;
    };
    std::vector<SplitGlob> globs;
    globs.reserve(patterns.size());

    TrieNode trie;
    for (const auto& pat : patterns) {
        auto sp = split_glob(pat);
        globs.push_back({sp.base, sp.pattern});
        auto comps = split_path_components(sp.base);
        trie.insert(comps.begin(), comps.end(), sp.pattern);
    }

    std::vector<std::pair<fs::path, std::vector<fs::path>>> raw_groups;
    trie.collect_groups(fs::path{}, raw_groups);

    std::vector<std::pair<fs::path, std::vector<std::string>>> result;
    result.reserve(raw_groups.size());
    for (auto& [base, pat_list] : raw_groups) {
        std::vector<std::string> strs;
        strs.reserve(pat_list.size());
        for (const auto& p : pat_list) {
            strs.push_back(p.string());
        }
        result.emplace_back(base, std::move(strs));
    }
    return result;
}

} // namespace yv::cache_info
