#pragma once

#include "yv/redacted.hpp"

#include <compare>
#include <cstdint>
#include <functional>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::git {

// ── GitOid ────────────────────────────────────────────────────────────────

enum class OidParseErrorKind {
    Empty,
    WrongLength,
    NotHex,
};

class OidParseError : public std::runtime_error {
public:
    OidParseError(OidParseErrorKind kind, const std::string& msg)
        : std::runtime_error(msg), kind_(kind) {}
    OidParseErrorKind kind() const noexcept { return kind_; }
private:
    OidParseErrorKind kind_;
};

/// Validated Git object identifier: 40-char SHA-1 or 64-char SHA-256 lowercase hex.
class GitOid {
public:
    GitOid() = default;

    /// Parse and validate a Git object ID (SHA-1 40 hex chars or SHA-256 64 hex chars).
    static GitOid parse(std::string_view input);

    /// Alias for parse().
    static std::optional<GitOid> try_parse(std::string_view input);

    const std::string& as_str() const noexcept { return hex_; }
    std::string_view short_str() const noexcept {
        return std::string_view(hex_).substr(0, std::min<std::size_t>(16, hex_.size()));
    }
    std::string_view as_short_str() const noexcept { return short_str(); }
    std::string_view as_tiny_str() const noexcept {
        return std::string_view(hex_).substr(0, std::min<std::size_t>(8, hex_.size()));
    }

    bool is_sha1() const noexcept { return hex_.size() == 40; }
    bool is_sha256() const noexcept { return hex_.size() == 64; }
    bool empty() const noexcept { return hex_.empty(); }

    bool operator==(const GitOid& o) const = default;
    std::strong_ordering operator<=>(const GitOid& o) const = default;

    friend std::ostream& operator<<(std::ostream& os, const GitOid& oid) {
        return os << oid.hex_;
    }

private:
    explicit GitOid(std::string hex) : hex_(std::move(hex)) {}
    std::string hex_;
};

// ── GitLfs ────────────────────────────────────────────────────────────────

enum class GitLfs {
    Disabled,
    Enabled,
};

/// Create GitLfs mode from UV_GIT_LFS environment variable.
GitLfs git_lfs_from_env();
GitLfs git_lfs_from_optional(std::optional<bool> value);

inline std::string to_string(GitLfs lfs) {
    return lfs == GitLfs::Enabled ? "enabled" : "disabled";
}

// ── GitReference ──────────────────────────────────────────────────────────

/// A reference to a commit or commit-ish inside a Git repository.
struct GitReference {
    enum class Kind : uint8_t {
        Commit,
        Branch,
        Tag,
        BranchOrTag,
        BranchOrTagOrCommit,
        NamedRef,
        DefaultBranch,
    };

    Kind kind = Kind::DefaultBranch;
    std::string value;
    std::optional<GitOid> commit_oid;

    GitReference() = default;

    static GitReference Commit(GitOid oid) {
        GitReference r;
        r.kind = Kind::Commit;
        r.value = oid.as_str();
        r.commit_oid = std::move(oid);
        return r;
    }
    static GitReference Branch(std::string name) {
        GitReference r;
        r.kind = Kind::Branch;
        r.value = std::move(name);
        return r;
    }
    static GitReference Tag(std::string name) {
        GitReference r;
        r.kind = Kind::Tag;
        r.value = std::move(name);
        return r;
    }
    static GitReference BranchOrTag(std::string name) {
        GitReference r;
        r.kind = Kind::BranchOrTag;
        r.value = std::move(name);
        return r;
    }
    static GitReference BranchOrTagOrCommit(std::string name) {
        GitReference r;
        r.kind = Kind::BranchOrTagOrCommit;
        r.value = std::move(name);
        return r;
    }
    static GitReference NamedRef(std::string name) {
        GitReference r;
        r.kind = Kind::NamedRef;
        r.value = std::move(name);
        return r;
    }
    static GitReference DefaultBranch() {
        return GitReference();
    }

    /// Construct from an arbitrary revision string (branch, tag, commit, named ref, or nullopt -> default).
    static GitReference from_rev(std::optional<std::string> rev);
    static GitReference from_rev(std::string_view rev) {
        return from_rev(std::optional<std::string>(std::string(rev)));
    }

    /// Convert to string if non-default, otherwise nullopt.
    std::optional<std::string> as_str() const;

    /// Convert to revision string (returns "HEAD" for DefaultBranch).
    std::string as_rev() const;

    /// Percent-encode revision for URL `@rev` segment (nullopt for DefaultBranch).
    std::optional<std::string> as_url_rev() const;

    /// Return commit OID if this reference is a full commit.
    std::optional<GitOid> as_commit() const { return commit_oid; }
    bool is_full_commit() const noexcept { return kind == Kind::Commit && commit_oid.has_value(); }

    /// Human-readable kind description.
    std::string kind_str() const;

    std::string to_string() const { return as_str().value_or("HEAD"); }

    bool operator==(const GitReference& o) const = default;
    std::strong_ordering operator<=>(const GitReference& o) const = default;
};

// ── Error diagnostics ─────────────────────────────────────────────────────

class GitUrlParseError : public std::runtime_error {
public:
    GitUrlParseError(const std::string& msg, std::string url_str = "")
        : std::runtime_error(msg), url_str_(std::move(url_str)) {}

    const std::string& url() const noexcept { return url_str_; }

private:
    std::string url_str_;
};

// ── GitHubRepository ──────────────────────────────────────────────────────

struct GitHubRepository {
    std::string owner;
    std::string repo;

    /// Parse https://github.com/{owner}/{repo}[.git].
    static std::optional<GitHubRepository> parse(const DisplaySafeUrl& url);
    static std::optional<GitHubRepository> parse(std::string_view url_str);

    bool operator==(const GitHubRepository&) const = default;
};

// ── GitUrl ────────────────────────────────────────────────────────────────

/// A URL reference to a Git repository.
///
/// Preserves both full upstream fields (parsed DisplaySafeUrl, GitReference, precise GitOid, GitLfs)
/// and legacy public fields `repository`, `reference`, `subdirectory` for backwards compatibility.
class GitUrl {
public:
    std::string repository;
    std::optional<std::string> reference;
    std::optional<std::string> subdirectory;

    GitUrl() = default;
    GitUrl(std::string repo,
           std::optional<std::string> ref = std::nullopt,
           std::optional<std::string> subdir = std::nullopt);

    GitUrl(DisplaySafeUrl url,
           GitReference ref,
           std::optional<GitOid> precise = std::nullopt,
           GitLfs lfs = GitLfs::Disabled);

    /// Parse a Git URL string handling git+https://, git+ssh://, git@host:org/repo, @rev, #subdirectory=.
    static std::variant<GitUrl, GitUrlParseError> parse(std::string_view input);
    static GitUrl parse_or_throw(std::string_view input);

    /// Return with updated precise commit OID (validates against full commit references).
    std::variant<GitUrl, GitUrlParseError> with_precise(GitOid oid) const;

    /// Return copy with updated GitReference (clears resolved commit if changed).
    GitUrl with_reference(GitReference ref) const;

    /// Return copy with updated GitLfs setting.
    GitUrl with_lfs(GitLfs lfs) const;

    const DisplaySafeUrl& url() const noexcept { return url_; }
    const DisplaySafeUrl& git_url() const noexcept { return url_; }
    const GitReference& git_reference() const noexcept { return git_ref_; }
    GitLfs lfs() const noexcept { return lfs_; }

    std::optional<GitOid> precise() const;
    std::optional<GitOid> resolved_commit() const noexcept { return resolved_; }

    /// Normalized canonical URL string (lowercased host/prefix, stripped creds & .git).
    std::string canonical_url() const;

    /// 16-char lowercase hex cache key digest.
    std::string cache_key() const;

    std::string to_string() const;

    bool operator==(const GitUrl& o) const;
    std::strong_ordering operator<=>(const GitUrl& o) const;

private:
    DisplaySafeUrl url_;
    GitReference git_ref_;
    std::optional<GitOid> resolved_;
    GitLfs lfs_ = GitLfs::Disabled;
};

// ── Compatible string helpers (used by yv-git and test_git.cpp) ───────────

/// Legacy helper: parse a Git URL string into GitUrl.
GitUrl parse_git_url(std::string_view url);

/// Format a GitUrl as string.
std::string to_string(const GitUrl& url);

/// Free-function formatter so `std::cout << git_url` works too.
inline std::ostream& operator<<(std::ostream& os, const GitUrl& url) {
    return os << url.to_string();
}

} // namespace yv::git

// Hash specializations
template <>
struct std::hash<yv::git::GitOid> {
    std::size_t operator()(const yv::git::GitOid& oid) const noexcept {
        return std::hash<std::string_view>{}(oid.as_str());
    }
};

template <>
struct std::hash<yv::git::GitReference> {
    std::size_t operator()(const yv::git::GitReference& ref) const noexcept {
        std::size_t h1 = std::hash<uint8_t>{}(static_cast<uint8_t>(ref.kind));
        std::size_t h2 = std::hash<std::string>{}(ref.value);
        return h1 ^ (h2 * 0x9e3779b97f4a7c15ULL);
    }
};

template <>
struct std::hash<yv::git::GitUrl> {
    std::size_t operator()(const yv::git::GitUrl& url) const noexcept {
        auto key = url.cache_key();
        return std::hash<std::string>{}(key);
    }
};
