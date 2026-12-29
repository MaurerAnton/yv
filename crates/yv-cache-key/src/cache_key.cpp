#include "yv/cache_key.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>
#include <stdexcept>

namespace yv::cache_key {

// ── Digest helpers ────────────────────────────────────────────────────────

std::string u64_to_le_hex(uint64_t num) {
    static constexpr char kHex[] = "0123456789abcdef";
    char buf[17];
    for (int i = 0; i < 8; ++i) {
        uint8_t b = static_cast<uint8_t>((num >> (i * 8)) & 0xFF);
        buf[i * 2] = kHex[b >> 4];
        buf[i * 2 + 1] = kHex[b & 0x0F];
    }
    buf[16] = '\0';
    return std::string(buf, 16);
}

std::optional<std::string> cache_name(std::string_view name, std::optional<std::size_t> max_len) {
    std::size_t limit = max_len.value_or(SIZE_MAX);

    bool all_hex = true;
    for (char c : name) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            all_hex = false;
            break;
        }
    }
    if (all_hex) {
        if (name.empty()) return std::nullopt;
        return std::string(name.substr(0, std::min(limit, name.size())));
    }

    std::string normalized;
    normalized.reserve(std::min(name.size(), limit));
    bool dash = false;
    std::size_t i = 0;
    for (char c : name) {
        if (i >= limit) break;
        ++i;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
            dash = false;
            normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        } else {
            if (!dash) {
                normalized.push_back('-');
                dash = true;
            }
        }
    }
    while (!normalized.empty() && normalized.back() == '-') normalized.pop_back();
    if (normalized.empty()) return std::nullopt;
    return normalized;
}

// ── Internal URL canonicalization helpers ─────────────────────────────────

namespace {

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string percent_decode_seg(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hex_digit(s[i + 1]);
            int lo = hex_digit(s[i + 2]);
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

/// Re-encode a decoded path segment for DisplaySafeUrl::set_path (matching Rust url::PathSegmentsMut::push).
/// Encodes '/' as %2F and '%' as %25 while preserving URL path-segment safe chars including '+' and '@'.
std::string encode_decoded_segment(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~' ||
            c == '!' || c == '$' || c == '&' || c == '\'' || c == '(' || c == ')' ||
            c == '*' || c == '+' || c == ',' || c == ';' || c == '=' || c == ':' || c == '@') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

bool has_git_extension(std::string_view path) {
    if (path.size() < 4) return false;
    auto last_slash = path.rfind('/');
    std::string_view filename = (last_slash == std::string_view::npos)
        ? path
        : path.substr(last_slash + 1);
    auto dot = filename.rfind('.');
    if (dot == std::string_view::npos) return false;
    std::string_view ext = filename.substr(dot + 1);
    if (ext.size() != 3) return false;
    return (std::tolower(static_cast<unsigned char>(ext[0])) == 'g' &&
            std::tolower(static_cast<unsigned char>(ext[1])) == 'i' &&
            std::tolower(static_cast<unsigned char>(ext[2])) == 't');
}

void normalize_git_path(DisplaySafeUrl& url, bool is_source) {
    // GitHub repository paths are case-insensitive.
    if (url.host() == "github.com") {
        std::string path = url.path();
        for (char& c : path) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        url.set_path(path);
    }

    std::string path = url.path();
    auto at_pos = path.rfind('@');
    if (at_pos != std::string::npos) {
        std::string prefix = path.substr(0, at_pos);
        std::string suffix = path.substr(at_pos + 1);
        if (is_source && has_git_extension(prefix)) {
            // Strip `.git` before the `@` reference separator.
            std::string stripped = prefix.substr(0, prefix.size() - 4);
            url.set_path(stripped + "@" + suffix);
        }
    } else if (has_git_extension(path)) {
        // Strip `.git` at the end of the last segment.
        auto slash = path.rfind('/');
        std::size_t seg_start = (slash == std::string::npos) ? 0 : slash + 1;
        path.erase(path.size() - 4);
        (void)seg_start;
        url.set_path(path);
    }
}

} // namespace

// ── CanonicalUrl ──────────────────────────────────────────────────────────

CanonicalUrl::CanonicalUrl(DisplaySafeUrl url)
    : _safe_url_(std::move(url)), _url(_safe_url_.as_str()) {}

CanonicalUrl::CanonicalUrl(std::string url) : CanonicalUrl(DisplaySafeUrl::parse_relaxed(url)) {}

CanonicalUrl::CanonicalUrl(std::string_view url)
    : CanonicalUrl(DisplaySafeUrl::parse_relaxed(url)) {}

CanonicalUrl CanonicalUrl::from_url(DisplaySafeUrl url) {
    std::string scheme = url.scheme();
    if (scheme.starts_with("git+")) {
        return canonicalize(std::move(url), true);
    }
    return canonicalize(std::move(url), false);
}

CanonicalUrl CanonicalUrl::for_git_source(DisplaySafeUrl url) {
    return canonicalize(std::move(url), true);
}

CanonicalUrl CanonicalUrl::canonicalize(DisplaySafeUrl url, bool is_git) {
    // Opaque URLs cannot be canonicalized as hierarchical URLs.
    if (url.cannot_be_a_base()) {
        CanonicalUrl res(std::move(url));
        res._url = res._safe_url_.as_str();
        return res;
    }

    // Strip credentials.
    url.set_password(std::nullopt);
    url.set_username("");

    // Strip a trailing slash.
    if (!url.path().empty() && url.path().back() == '/') {
        url.pop_if_empty_path_segment();
    }

    if (is_git) {
        normalize_git_path(url, true);
    } else {
        std::string scheme = url.scheme();
        if (scheme == "http" || scheme == "https") {
            // Preserve HTTP path escapes because servers may route encoded and decoded paths differently.
            CanonicalUrl res(std::move(url));
            res._url = res._safe_url_.as_str();
            return res;
        }
    }

    // Decode any percent-encoded characters in the path segments for non-HTTP / Git URLs.
    std::string path = url.path();
    if (path.find('%') != std::string::npos) {
        auto segs = url.path_segments();
        if (segs.has_value()) {
            std::string rebuilt;
            for (std::size_t i = 0; i < segs->size(); ++i) {
                if (i > 0) rebuilt.push_back('/');
                rebuilt += encode_decoded_segment(percent_decode_seg((*segs)[i]));
            }
            if (!rebuilt.empty() && rebuilt.front() != '/') {
                rebuilt.insert(rebuilt.begin(), '/');
            }
            url.set_path(rebuilt);
        }
    }

    CanonicalUrl res(std::move(url));
    res._url = res._safe_url_.as_str();
    return res;
}

// ── GitUpstreamUrl ────────────────────────────────────────────────────────

GitUpstreamUrl::GitUpstreamUrl(const DisplaySafeUrl& url) : _url(url) {
    _url.set_fragment(std::nullopt);
    _url.set_query(std::nullopt);
    // Apply git upstream canonicalization: strip credentials, trailing slash, .git extension,
    // lowercase github.com paths, decode percent-encoded path segments.
    if (!_url.cannot_be_a_base()) {
        _url.set_password(std::nullopt);
        _url.set_username("");
        if (!_url.path().empty() && _url.path().back() == '/') {
            _url.pop_if_empty_path_segment();
        }
        normalize_git_path(_url, false);

        std::string path = _url.path();
        if (path.find('%') != std::string::npos) {
            auto segs = _url.path_segments();
            if (segs.has_value()) {
                std::string rebuilt;
                for (std::size_t i = 0; i < segs->size(); ++i) {
                    if (i > 0) rebuilt.push_back('/');
                    rebuilt += encode_decoded_segment(percent_decode_seg((*segs)[i]));
                }
                if (!rebuilt.empty() && rebuilt.front() != '/') {
                    rebuilt.insert(rebuilt.begin(), '/');
                }
                _url.set_path(rebuilt);
            }
        }
    }
    _raw = _url.as_str();
}

GitUpstreamUrl GitUpstreamUrl::parse(std::string_view url) {
    return GitUpstreamUrl(DisplaySafeUrl::parse(url));
}

std::string GitUpstreamUrl::checkout_digest(bool lfs_enabled) const {
    CacheKeyHasher h;
    yv::cache_key::cache_key(_raw, h);
    yv::cache_key::cache_key(lfs_enabled, h);
    return u64_to_le_hex(h.finish());
}

// ── RepositoryUrl ─────────────────────────────────────────────────────────

RepositoryUrl::RepositoryUrl(std::string url, std::optional<bool> lfs)
    : _url(std::move(url)), _lfs(lfs) {
    if (_url.starts_with("git+")) {
        _url = _url.substr(4);
    }

    auto hash_pos = _url.find('#');
    auto query_pos = _url.find('?');
    auto cut = std::min(hash_pos, query_pos);

    // Remove @ref suffix from path (after authority).
    auto scheme_pos = _url.find("://");
    if (scheme_pos != std::string::npos) {
        auto slash = _url.find('/', scheme_pos + 3);
        if (slash != std::string::npos) {
            auto end_limit = (cut == std::string::npos) ? _url.size() : cut;
            auto ref_at = _url.rfind('@', end_limit - 1);
            if (ref_at != std::string::npos && ref_at > slash) {
                _url.erase(ref_at, end_limit - ref_at);
                if (cut != std::string::npos && cut > ref_at) {
                    cut -= (end_limit - ref_at);
                }
            }
        }
    }

    hash_pos = _url.find('#');
    query_pos = _url.find('?');
    cut = std::min(hash_pos, query_pos);
    if (cut != std::string::npos) {
        _url.erase(cut);
    }

    if (!_url.empty() && _url.back() == '/') {
        _url.pop_back();
    }
}

} // namespace yv::cache_key
