#include "yv/cache_info.hpp"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <deque>

namespace yv::cache_info {

// === CacheInfo::from_directory ===

CacheInfo CacheInfo::from_directory(const fs::path& dir) {
    CacheInfo ci;

    // Read pyproject.toml for cache-keys config
    auto pyproject_path = dir / "pyproject.toml";
    std::vector<CacheKeyEntry> cache_keys;
    if (fs::exists(pyproject_path)) {
        // Simplified: just use defaults for now (actual TOML parsing would be needed)
    }

    // Default cache keys if none configured
    if (cache_keys.empty()) {
        cache_keys = {
            { CacheKeyType::File, "pyproject.toml" },
            { CacheKeyType::File, "setup.py" },
            { CacheKeyType::File, "setup.cfg" },
            { CacheKeyType::Directory, "src" },
        };
    }

    std::optional<std::pair<fs::path, Timestamp>> last_changed;
    std::vector<std::string> globs;

    for (const auto& ck : cache_keys) {
        switch (ck.type) {
        case CacheKeyType::Path:
        case CacheKeyType::File: {
            // Check if it contains glob characters
            bool is_glob = false;
            for (char c : ck.file_or_path) {
                if (c == '*' || c == '?' || c == '[' || c == '{') { is_glob = true; break; }
            }
            if (is_glob) { globs.push_back(ck.file_or_path); break; }

            auto path = dir / ck.file_or_path;
            std::error_code ec;
            if (!fs::exists(path, ec) || !fs::is_regular_file(path, ec)) break;

            auto ts = Timestamp::from_path(path);
            if (!last_changed || last_changed->second < ts)
                last_changed = {path, ts};
            break;
        }
        case CacheKeyType::Directory: {
            auto path = dir / ck.file_or_path;
            std::error_code ec;
            if (!fs::exists(path, ec) || !fs::is_directory(path, ec)) {
                ci._directories[ck.file_or_path] = std::nullopt;
                break;
            }
            auto ts = Timestamp::from_path(path);
            ci._directories[ck.file_or_path] = DirectoryTimestamp{ts};
            break;
        }
        case CacheKeyType::Git: {
            auto commit = read_commit_from_repository(dir);
            if (commit) ci._commit = *commit;
            auto tags = read_tags_from_repository(dir);
            if (tags) ci._tags = *tags;
            break;
        }
        case CacheKeyType::Environment: {
            if (ck.env.has_value()) {
                const char* val = std::getenv(ck.env->c_str());
                ci._env[*ck.env] = val ? std::optional<std::string>(val) : std::nullopt;
            }
            break;
        }
        }
    }

    // Process globs - simplified: just walk matching files
    for (const auto& g : globs) {
        // Simple glob pattern matching (not full globwalk, but functional)
        auto pattern_path = dir / g;
        auto parent = pattern_path.parent_path();
        auto filename = pattern_path.filename().string();
        std::error_code ec;
        if (fs::exists(parent, ec) && fs::is_directory(parent, ec)) {
            for (const auto& entry : fs::directory_iterator(parent, ec)) {
                if (ec) break;
                if (entry.is_regular_file()) {
                    auto ts = Timestamp::from_path(entry.path());
                    if (!last_changed || last_changed->second < ts)
                        last_changed = {entry.path(), ts};
                }
            }
        }
    }

    if (last_changed)
        ci._timestamp = last_changed->second;

    return ci;
}

// === Git helpers ===

std::optional<Commit> read_commit_from_repository(const fs::path& dir) {
    // Walk up to find .git
    fs::path git_dir;
    for (auto p = fs::absolute(dir); p.has_parent_path(); p = p.parent_path()) {
        auto candidate = p / ".git";
        if (fs::exists(candidate)) { git_dir = candidate; break; }
    }
    if (git_dir.empty()) return std::nullopt;

    auto head_path = git_dir / "HEAD";
    if (!fs::exists(head_path)) {
        // Check worktree
        if (fs::is_regular_file(git_dir)) {
            std::ifstream f(git_dir);
            std::string line;
            if (std::getline(f, line) && line.starts_with("gitdir: ")) {
                auto worktree = line.substr(8);
                // Trim
                while (!worktree.empty() && std::isspace(static_cast<unsigned char>(worktree.back()))) worktree.pop_back();
                head_path = fs::path(worktree) / "HEAD";
            }
        }
    }

    std::ifstream head_f(head_path);
    if (!head_f) return std::nullopt;
    std::string content;
    std::getline(head_f, content);

    // Parse: either "<40-char commit>" or "ref: refs/heads/..."
    Commit result;
    if (content.starts_with("ref: ")) {
        auto ref_path_str = content.substr(5);
        while (!ref_path_str.empty() && std::isspace(static_cast<unsigned char>(ref_path_str.back()))) ref_path_str.pop_back();
        auto ref_path = git_dir / ref_path_str;
        std::ifstream rf(ref_path);
        if (rf) {
            std::string hash;
            std::getline(rf, hash);
            while (!hash.empty() && std::isspace(static_cast<unsigned char>(hash.back()))) hash.pop_back();
            result.hash = hash;
        }
    } else {
        while (!content.empty() && std::isspace(static_cast<unsigned char>(content.back()))) content.pop_back();
        result.hash = content;
    }

    if (!result.valid()) return std::nullopt;
    return result;
}

std::optional<Tags> read_tags_from_repository(const fs::path& dir) {
    fs::path git_dir;
    for (auto p = fs::absolute(dir); p.has_parent_path(); p = p.parent_path()) {
        auto candidate = p / ".git";
        if (fs::exists(candidate)) { git_dir = candidate; break; }
    }
    if (git_dir.empty()) return std::nullopt;

    auto tags_dir = git_dir / "refs" / "tags";
    if (!fs::exists(tags_dir)) return std::nullopt;

    Tags result;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(tags_dir, ec); it != fs::recursive_directory_iterator(); ++it) {
        if (ec) break;
        if (it->is_regular_file()) {
            auto rel = fs::relative(it->path(), tags_dir).string();
            std::ifstream f(it->path());
            std::string hash;
            if (std::getline(f, hash)) {
                while (!hash.empty() && std::isspace(static_cast<unsigned char>(hash.back()))) hash.pop_back();
                if (hash.size() == 40 && std::ranges::all_of(hash, [](char c){ return std::isxdigit(static_cast<unsigned char>(c)); }))
                    result[rel] = hash;
            }
        }
    }
    return result;
}

// === Glob splitting ===

/// Check if a path component is glob-like
static bool is_glob_like(const fs::path& component) {
    auto s = component.string();
    return s.find_first_of("*{}?[]") != std::string::npos;
}

GlobParts split_glob(std::string_view pattern) {
    GlobParts result;
    bool globbing = false;
    fs::path prev;

    fs::path p(pattern);
    for (const auto& part : p) {
        if (!prev.empty() && prev != ".") {
            if (globbing)
                result.pattern /= prev;
            else
                result.base /= prev;
        }
        if (!globbing)
            globbing = is_glob_like(part);
        prev = part;
    }
    // Push last component
    if (!prev.empty()) {
        // If we found glob chars or it's a normal component, put in pattern
        if (globbing || !prev.has_parent_path() || (prev.string().find_first_of("/\\") == std::string::npos))
            result.pattern /= prev;
        else
            result.base /= prev;
    }
    return result;
}

// Trie-based glob clustering (simplified: just group by base)
std::vector<std::pair<fs::path, std::vector<std::string>>> cluster_globs(const std::vector<std::string>& patterns) {
    std::map<fs::path, std::vector<std::string>> groups;
    for (const auto& s : patterns) {
        auto parts = split_glob(s);
        groups[parts.base].push_back(parts.pattern.string());
    }
    std::vector<std::pair<fs::path, std::vector<std::string>>> result;
    for (auto& [base, pats] : groups)
        result.emplace_back(base, std::move(pats));
    return result;
}

} // namespace yv::cache_info
