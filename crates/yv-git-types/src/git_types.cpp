#include "yv/git_types.hpp"
#include "yv/cache_key.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace yv::git {

// ── Helpers ───────────────────────────────────────────────────────────────

static bool is_hex_digit(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

/// Percent-encode a Git revision for URL `@rev` (matches Rust GIT_REFERENCE_ENCODE_SET:
/// encodes everything non-alphanumeric except '/', '-', '.', '_', '~').
static std::string encode_git_reference(std::string_view rev) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(rev.size());
    for (unsigned char c : rev) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '/' || c == '-' || c == '.' || c == '_' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

static std::string percent_decode_lossy(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hex(s[i + 1]);
            int lo = hex(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

// ── GitOid ────────────────────────────────────────────────────────────────

GitOid GitOid::parse(std::string_view input) {
    if (input.empty()) {
        throw OidParseError(OidParseErrorKind::Empty, "Object ID cannot be parsed from empty string");
    }
    if (input.size() != 40 && input.size() != 64) {
        throw OidParseError(OidParseErrorKind::WrongLength, "Object ID must be exactly 40 hex characters");
    }
    for (char c : input) {
        if (!is_hex_digit(c)) {
            throw OidParseError(OidParseErrorKind::NotHex, "Object ID must be valid hex characters");
        }
    }
    return GitOid(to_lower_ascii(input));
}

std::optional<GitOid> GitOid::try_parse(std::string_view input) {
    try {
        return parse(input);
    } catch (...) {
        return std::nullopt;
    }
}

// ── GitLfs ────────────────────────────────────────────────────────────────

GitLfs git_lfs_from_env() {
    const char* val = std::getenv("UV_GIT_LFS");
    if (!val || val[0] == '\0') return GitLfs::Disabled;
    std::string s = to_lower_ascii(val);
    if (s == "y" || s == "yes" || s == "t" || s == "true" || s == "on" || s == "1") {
        return GitLfs::Enabled;
    }
    return GitLfs::Disabled;
}

GitLfs git_lfs_from_optional(std::optional<bool> value) {
    if (value.has_value()) return *value ? GitLfs::Enabled : GitLfs::Disabled;
    return git_lfs_from_env();
}

// ── GitReference ──────────────────────────────────────────────────────────

static bool looks_like_commit_hash(std::string_view rev) {
    if (rev.size() < 7) return false;
    return std::all_of(rev.begin(), rev.end(), is_hex_digit);
}

GitReference GitReference::from_rev(std::optional<std::string> rev) {
    if (!rev.has_value() || rev->empty()) {
        return GitReference::DefaultBranch();
    }
    const std::string& s = *rev;
    if (s.starts_with("refs/")) {
        return GitReference::NamedRef(s);
    }
    if (auto oid = GitOid::try_parse(s)) {
        return GitReference::Commit(std::move(*oid));
    }
    if (looks_like_commit_hash(s)) {
        return GitReference::BranchOrTagOrCommit(s);
    }
    return GitReference::BranchOrTag(s);
}

std::optional<std::string> GitReference::as_str() const {
    if (kind == Kind::DefaultBranch) return std::nullopt;
    return value;
}

std::string GitReference::as_rev() const {
    if (kind == Kind::DefaultBranch) return "HEAD";
    return value;
}

std::optional<std::string> GitReference::as_url_rev() const {
    auto s = as_str();
    if (!s.has_value()) return std::nullopt;
    return encode_git_reference(*s);
}

std::string GitReference::kind_str() const {
    switch (kind) {
        case Kind::Commit: return "commit";
        case Kind::Branch: return "branch";
        case Kind::Tag: return "tag";
        case Kind::BranchOrTag: return "branch or tag";
        case Kind::BranchOrTagOrCommit: return "branch, tag, or commit";
        case Kind::NamedRef: return "ref";
        case Kind::DefaultBranch: return "default branch";
    }
    return "branch, tag, or commit";
}

// ── GitHubRepository ──────────────────────────────────────────────────────

std::optional<GitHubRepository> GitHubRepository::parse(const DisplaySafeUrl& url) {
    if (url.host() != "github.com") {
        return std::nullopt;
    }
    auto segs_opt = url.path_segments();
    if (!segs_opt.has_value()) return std::nullopt;
    const auto& segs = *segs_opt;
    if (segs.size() < 2) return std::nullopt;
    // Ignore a trailing empty segment from trailing slash
    std::size_t count = segs.size();
    if (count > 2 && segs.back().empty()) --count;
    if (count != 2) return std::nullopt;
    std::string owner = segs[0];
    std::string repo = segs[1];
    if (owner.empty() || repo.empty()) return std::nullopt;
    if (repo.size() > 4 && repo.ends_with(".git")) {
        repo.resize(repo.size() - 4);
    }
    return GitHubRepository{std::move(owner), std::move(repo)};
}

std::optional<GitHubRepository> GitHubRepository::parse(std::string_view url_str) {
    try {
        auto url = DisplaySafeUrl::parse_relaxed(url_str);
        return parse(url);
    } catch (...) {
        return std::nullopt;
    }
}

// ── GitUrl ────────────────────────────────────────────────────────────────

GitUrl::GitUrl(std::string repo,
               std::optional<std::string> ref,
               std::optional<std::string> subdir)
    : repository(std::move(repo)),
      reference(std::move(ref)),
      subdirectory(std::move(subdir)) {
    // Populate structured fields from legacy string inputs.
    try {
        std::string parse_target = repository;
        if (reference.has_value() && !parse_target.empty()) {
            parse_target += "@" + *reference;
        }
        if (subdirectory.has_value()) {
            parse_target += "#subdirectory=" + *subdirectory;
        }
        auto parsed = GitUrl::parse(parse_target);
        if (std::holds_alternative<GitUrl>(parsed)) {
            const GitUrl& p = std::get<GitUrl>(parsed);
            url_ = p.url_;
            git_ref_ = p.git_ref_;
            resolved_ = p.resolved_;
            lfs_ = p.lfs_;
            repository = p.repository;
        } else {
            url_ = DisplaySafeUrl::from_raw(repository);
        }
    } catch (...) {
        try {
            url_ = DisplaySafeUrl::from_raw(repository);
        } catch (...) {}
    }
}

GitUrl::GitUrl(DisplaySafeUrl url,
               GitReference ref,
               std::optional<GitOid> precise,
               GitLfs lfs)
    : git_ref_(ref),
      lfs_(lfs) {
    url.set_fragment(std::nullopt);
    url.set_query(std::nullopt);
    url_ = DisplaySafeUrl::parse_relaxed(url.as_str());
    repository = url_.to_raw_string();
    subdirectory = std::nullopt;

    if (git_ref_.kind != GitReference::Kind::DefaultBranch) {
        if (auto s = git_ref_.as_str()) reference = *s;
    }

    if (precise.has_value()) {
        auto res = with_precise(*precise);
        if (std::holds_alternative<GitUrl>(res)) {
            *this = std::get<GitUrl>(std::move(res));
        } else {
            throw std::get<GitUrlParseError>(std::move(res));
        }
    }
}

GitUrl GitUrl::parse_or_throw(std::string_view input) {
    auto res = parse(input);
    if (std::holds_alternative<GitUrlParseError>(res)) {
        throw std::get<GitUrlParseError>(std::move(res));
    }
    return std::get<GitUrl>(std::move(res));
}

std::variant<GitUrl, GitUrlParseError> GitUrl::parse(std::string_view input) {
    std::string raw(input);
    // Trim leading/trailing whitespace.
    while (!raw.empty() && static_cast<unsigned char>(raw.front()) <= 0x20) raw.erase(raw.begin());
    while (!raw.empty() && static_cast<unsigned char>(raw.back()) <= 0x20) raw.pop_back();
    if (raw.empty()) {
        return GitUrlParseError("Invalid empty Git URL");
    }

    std::string work = raw;

    // Split fragment (#subdirectory=... or other fragment) before URL parsing.
    std::optional<std::string> subdirectory;
    auto hash_pos = work.find('#');
    if (hash_pos != std::string::npos) {
        std::string frag = work.substr(hash_pos + 1);
        work = work.substr(0, hash_pos);
        constexpr std::string_view kSubdir = "subdirectory=";
        if (frag.starts_with(kSubdir)) {
            subdirectory = frag.substr(kSubdir.size());
        }
    }

    // Handle `git+` prefix (e.g. git+https://..., git+ssh://..., git+file://...).
    std::string had_git_plus = "";
    if (work.starts_with("git+")) {
        work = work.substr(4);
    }

    // Handle SCP-like SSH syntax: git@github.com:org/repo.git[@rev]
    // Condition: no "://" and contains ':' after an '@' before any '/'.
    if (work.find("://") == std::string::npos) {
        auto at_pos = work.find('@');
        auto colon_pos = work.find(':');
        auto slash_pos = work.find('/');
        if (at_pos != std::string::npos && colon_pos != std::string::npos &&
            at_pos < colon_pos && (slash_pos == std::string::npos || colon_pos < slash_pos)) {
            std::string user_host = work.substr(0, colon_pos);
            std::string path_part = work.substr(colon_pos + 1);
            work = "ssh://" + user_host + "/" + path_part;
        }
    }

    // Parse as DisplaySafeUrl.
    DisplaySafeUrl url;
    try {
        url = DisplaySafeUrl::parse_relaxed(work);
    } catch (const DisplaySafeUrlError& e) {
        return GitUrlParseError(std::string("Invalid Git URL `") + work + "`: " + e.what(), work);
    }

    // Ensure scheme is supported.
    std::string scheme = url.scheme();
    if (scheme != "http" && scheme != "https" && scheme != "ssh" && scheme != "file") {
        return GitUrlParseError(
            "Unsupported Git URL scheme `" + scheme + ":` in `" + url.to_redacted_string() +
                "` (expected one of `https:`, `ssh:`, or `file:`)",
            url.to_raw_string());
    }

    // Remove query parameters and fragments from repository URL.
    url.set_fragment(std::nullopt);
    url.set_query(std::nullopt);

    // Reject ambiguous revisions (path contains multiple '@').
    std::string path = url.path();
    auto first_at = path.find('@');
    if (first_at != std::string::npos && path.find('@', first_at + 1) != std::string::npos) {
        return GitUrlParseError(
            "Ambiguous Git URL `" + url.to_redacted_string() +
                "`: the path contains multiple `@` characters. If the Git revision contains `@`, percent-encode it as `%40`",
            url.to_raw_string());
    }

    // Extract optional @rev suffix from path.
    GitReference ref = GitReference::DefaultBranch();
    auto at_pos = path.rfind('@');
    if (at_pos != std::string::npos) {
        std::string prefix = path.substr(0, at_pos);
        std::string suffix = path.substr(at_pos + 1);
        std::string decoded_rev = percent_decode_lossy(suffix);
        ref = GitReference::from_rev(std::string_view(decoded_rev));
        url.set_path(prefix);
        path = prefix;
    }

    if (url.path().empty() && url.has_host()) {
        url.set_path("/");
    }

    GitUrl result;
    result.url_ = url;
    result.git_ref_ = ref;
    result.lfs_ = GitLfs::Disabled;
    result.repository = url.to_raw_string();
    if (auto ref_str = ref.as_str()) {
        result.reference = *ref_str;
    }
    result.subdirectory = subdirectory;
    return result;
}

std::variant<GitUrl, GitUrlParseError> GitUrl::with_precise(GitOid oid) const {
    if (auto commit = git_ref_.as_commit()) {
        if (*commit != oid) {
            std::string msg =
                "Exact Git revision `" + commit->as_str() + "` does not match precise commit `" +
                oid.as_str() + "` for `" + url_.to_redacted_string() + "`";
            return GitUrlParseError(msg, url_.to_raw_string());
        }
        return *this;
    }
    GitUrl copy = *this;
    copy.resolved_ = std::move(oid);
    return copy;
}

GitUrl GitUrl::with_reference(GitReference ref) const {
    GitUrl copy = *this;
    if (copy.git_ref_ != ref) {
        copy.resolved_.reset();
        copy.git_ref_ = std::move(ref);
        copy.reference.reset();
        if (auto s = copy.git_ref_.as_str()) {
            copy.reference = *s;
        }
    }
    return copy;
}

GitUrl GitUrl::with_lfs(GitLfs lfs) const {
    GitUrl copy = *this;
    copy.lfs_ = lfs;
    return copy;
}

std::optional<GitOid> GitUrl::precise() const {
    if (auto commit = git_ref_.as_commit()) return commit;
    return resolved_;
}

std::string GitUrl::canonical_url() const {
    try {
        return yv::cache_key::GitUpstreamUrl(url_).str();
    } catch (...) {
        return url_.to_raw_string();
    }
}

std::string GitUrl::cache_key() const {
    auto h = yv::cache_key::CacheKeyHasher{};
    yv::cache_key::cache_key(canonical_url(), h);
    yv::cache_key::cache_key(git_ref_.kind_str(), h);
    yv::cache_key::cache_key(git_ref_.value, h);
    if (auto p = precise()) {
        yv::cache_key::cache_key(std::string_view(p->as_str()), h);
    } else {
        yv::cache_key::cache_key(std::string_view(""), h);
    }
    yv::cache_key::cache_key(subdirectory.value_or(""), h);
    yv::cache_key::cache_key(lfs_ == GitLfs::Enabled, h);
    return yv::cache_key::u64_to_le_hex(h.finish());
}

std::string GitUrl::to_string() const {
    std::string out = url_.has_host() ? url_.to_raw_string() : repository;
    auto p = precise();
    if (p.has_value()) {
        out += "@" + p->as_str();
    } else if (auto rev = git_ref_.as_url_rev()) {
        out += "@" + *rev;
    }
    if (subdirectory.has_value()) {
        out += "#subdirectory=" + *subdirectory;
    }
    return out;
}

bool GitUrl::operator==(const GitUrl& o) const {
    return canonical_url() == o.canonical_url() &&
           git_ref_ == o.git_ref_ &&
           resolved_ == o.resolved_ &&
           lfs_ == o.lfs_ &&
           subdirectory == o.subdirectory;
}

std::strong_ordering GitUrl::operator<=>(const GitUrl& o) const {
    auto c1 = canonical_url().compare(o.canonical_url());
    if (c1 < 0) return std::strong_ordering::less;
    if (c1 > 0) return std::strong_ordering::greater;
    if (auto cmp = (git_ref_ <=> o.git_ref_); cmp != 0) return cmp;
    if (auto cmp = (resolved_ <=> o.resolved_); cmp != 0) return cmp;
    if (auto cmp = (lfs_ <=> o.lfs_); cmp != 0) return cmp;
    return subdirectory <=> o.subdirectory;
}

// ── Compatible string helpers ─────────────────────────────────────────────

GitUrl parse_git_url(std::string_view url) {
    return GitUrl::parse_or_throw(url);
}

std::string to_string(const GitUrl& url) {
    return url.to_string();
}

} // namespace yv::git
