#include "yv/redacted.hpp"

#include <cctype>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace yv {

// ── Sensitive query parameters ────────────────────────────────────────────

static constexpr std::string_view SENSITIVE_QUERY_PARAMETERS[] = {
    "X-Amz-Credential",
    "X-Amz-Security-Token",
    "X-Amz-Signature",
};

static bool is_sensitive_query_parameter(std::string_view key) {
    for (auto sensitive : SENSITIVE_QUERY_PARAMETERS) {
        // Case-insensitive comparison
        if (key.size() == sensitive.size()) {
            bool match = true;
            for (std::size_t i = 0; i < key.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(key[i])) !=
                    std::tolower(static_cast<unsigned char>(sensitive[i]))) {
                    match = false;
                    break;
                }
            }
            if (match) return true;
        }
    }
    return false;
}

// ── URL percent-decoding helper ───────────────────────────────────────────

static std::string percent_decode(std::string_view s) {
    std::string result;
    result.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            char hex[3] = {s[i + 1], s[i + 2], '\0'};
            char* end = nullptr;
            long val = std::strtol(hex, &end, 16);
            if (end == hex + 2) {
                result.push_back(static_cast<char>(val));
                i += 2;
                continue;
            }
        } else if (s[i] == '+') {
            result.push_back(' ');
            continue;
        }
        result.push_back(s[i]);
    }
    return result;
}

// ── URL percent-encoding helper ───────────────────────────────────────────

static std::string percent_encode(std::string_view s) {
    std::string result;
    result.reserve(s.size());
    for (char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            result.push_back(c);
        } else {
            result.push_back('%');
            char buf[3];
            std::snprintf(buf, sizeof(buf), "%02X", static_cast<unsigned char>(c));
            result.append(buf);
        }
    }
    return result;
}

// ── credential-like pattern detection ─────────────────────────────────────

bool has_credential_like_pattern(std::string_view s) {
    std::size_t pos = 0;
    while (pos < s.size()) {
        auto colon_pos = s.find(':', pos);
        if (colon_pos == std::string_view::npos) break;

        std::string_view after = s.substr(colon_pos + 1);
        // If the colon is followed by "//", consider it a URL scheme and skip.
        if (after.starts_with("//")) {
            pos = colon_pos + 1;
            continue;
        }
        // Check if there's an @ after this colon.
        if (after.find('@') != std::string_view::npos) {
            return true;
        }
        pos = colon_pos + 1;
    }
    return false;
}

// ── URL parser helper ─────────────────────────────────────────────────────

struct ParsedUrl {
    std::string scheme;
    std::string authority_part; // "user:pass@host:port"
    std::string userinfo;
    std::string host;
    std::string port_str;
    std::string path;
    std::string query;
    std::string fragment;

    bool has_authority = false;
    bool cannot_be_a_base = false;
};

static bool is_ssh_git_username(const ParsedUrl& p) {
    if (p.userinfo != "git") return false;
    // Check for "git" username with no password in ssh schemes
    if (p.scheme == "ssh" || p.scheme == "git+ssh") return true;
    return false;
}

// Parse a URL string. This is a simplified parser that handles the cases
// needed for credential/query redaction.
static ParsedUrl parse_url(std::string_view input) {
    ParsedUrl result;
    std::string_view remaining = input;

    // 1. Scheme: find "://" or ":"
    auto scheme_end = remaining.find("://");
    if (scheme_end != std::string_view::npos) {
        result.scheme = remaining.substr(0, scheme_end);
        remaining = remaining.substr(scheme_end + 3);
        result.has_authority = true;
    } else {
        // Check for schemes like "mailto:", "c:", "file:"
        auto colon = remaining.find(':');
        if (colon != std::string_view::npos && colon < remaining.find('/')) {
            result.scheme = remaining.substr(0, colon);
            remaining = remaining.substr(colon + 1);
            if (result.scheme == "mailto") {
                result.cannot_be_a_base = true;
            }
        }
    }

    // 2. Authority: everything before '/', '?', '#' (if we have authority)
    if (result.has_authority && !result.cannot_be_a_base) {
        auto auth_end = remaining.find_first_of("/?#");
        std::string_view authority;
        if (auth_end == std::string_view::npos) {
            authority = remaining;
            remaining = "";
        } else {
            authority = remaining.substr(0, auth_end);
            remaining = remaining.substr(auth_end);
        }

        result.authority_part = std::string(authority);

        // Split userinfo@host:port
        auto at_pos = authority.rfind('@');
        if (at_pos != std::string_view::npos) {
            result.userinfo = std::string(authority.substr(0, at_pos));
            authority = authority.substr(at_pos + 1);
        }

        // host:port
        auto colon_pos = authority.rfind(':');
        // Check for IPv6 [...] address
        if (authority.starts_with('[')) {
            auto bracket_end = authority.find(']');
            if (bracket_end != std::string_view::npos) {
                result.host = std::string(authority.substr(1, bracket_end - 1));
                std::string_view after_bracket = authority.substr(bracket_end + 1);
                if (after_bracket.starts_with(':')) {
                    result.port_str = std::string(after_bracket.substr(1));
                }
            } else {
                result.host = std::string(authority);
            }
        } else if (colon_pos != std::string_view::npos) {
            result.host = std::string(authority.substr(0, colon_pos));
            result.port_str = std::string(authority.substr(colon_pos + 1));
        } else {
            result.host = std::string(authority);
        }
    } else if (!result.cannot_be_a_base) {
        // No authority, remaining is path+query+fragment
    }

    // 3. Path: everything before '?' or '#'
    if (!remaining.empty() && remaining[0] == '/') {
        auto path_end = remaining.find_first_of("?#");
        if (path_end == std::string_view::npos) {
            result.path = std::string(remaining);
            remaining = "";
        } else {
            result.path = std::string(remaining.substr(0, path_end));
            remaining = remaining.substr(path_end);
        }
    } else if (!remaining.empty() && remaining[0] != '?' && remaining[0] != '#') {
        // Path without leading slash on non-authority URLs
        auto path_end = remaining.find_first_of("?#");
        if (path_end == std::string_view::npos) {
            result.path = std::string(remaining);
            remaining = "";
        } else {
            result.path = std::string(remaining.substr(0, path_end));
            remaining = remaining.substr(path_end);
        }
    }

    // 4. Query: after '?', before '#'
    if (!remaining.empty() && remaining[0] == '?') {
        remaining = remaining.substr(1);
        auto query_end = remaining.find('#');
        if (query_end == std::string_view::npos) {
            result.query = std::string(remaining);
            remaining = "";
        } else {
            result.query = std::string(remaining.substr(0, query_end));
            remaining = remaining.substr(query_end);
        }
    }

    // 5. Fragment: after '#'
    if (!remaining.empty() && remaining[0] == '#') {
        result.fragment = std::string(remaining.substr(1));
    }

    return result;
}

// Parse query string into key-value pairs (percent-decoded)
static std::vector<std::pair<std::string, std::string>> parse_query_pairs(std::string_view query) {
    std::vector<std::pair<std::string, std::string>> pairs;
    if (query.empty()) return pairs;

    std::size_t pos = 0;
    while (pos < query.size()) {
        auto amp = query.find('&', pos);
        std::string_view pair = (amp == std::string_view::npos)
            ? query.substr(pos)
            : query.substr(pos, amp - pos);

        auto eq = pair.find('=');
        std::string key, value;
        if (eq == std::string_view::npos) {
            key = percent_decode(pair);
        } else {
            key = percent_decode(pair.substr(0, eq));
            value = percent_decode(pair.substr(eq + 1));
        }
        pairs.emplace_back(std::move(key), std::move(value));

        if (amp == std::string_view::npos) break;
        pos = amp + 1;
    }

    return pairs;
}

// ── DisplaySafeUrl implementation ─────────────────────────────────────────

DisplaySafeUrl DisplaySafeUrl::parse(std::string_view input) {
    auto parsed = parse_url(input);

    // Reject ambiguous credentials
    if (parsed.scheme != "file" && parsed.userinfo.empty()) {
        // Check if path or fragment has credential-like pattern
        bool path_has = has_credential_like_pattern(parsed.path);
        bool frag_has = has_credential_like_pattern(parsed.fragment);

        if (path_has || frag_has) {
            // Build redacted error message
            auto colon_pos = std::string_view(input).find(':');
            auto at_pos = std::string_view(input).rfind('@');

            std::string redacted;
            if (colon_pos != std::string_view::npos && at_pos != std::string_view::npos) {
                redacted = std::string(input.substr(0, colon_pos + 1)) + "***" + std::string(input.substr(at_pos));
            } else {
                redacted = std::string(input);
            }

            throw DisplaySafeUrlError(
                "ambiguous user/pass authority in URL (not percent-encoded?): " + redacted,
                DisplaySafeUrlErrorKind::AmbiguousAuthority);
        }
    }

    return DisplaySafeUrl(std::string(input));
}

std::string DisplaySafeUrl::scheme() const {
    return parse_url(raw_).scheme;
}

std::string DisplaySafeUrl::host() const {
    return parse_url(raw_).host;
}

std::optional<std::string> DisplaySafeUrl::username() const {
    auto p = parse_url(raw_);
    if (p.userinfo.empty()) return std::nullopt;
    auto colon = p.userinfo.find(':');
    if (colon == std::string::npos) {
        return p.userinfo;
    }
    return p.userinfo.substr(0, colon);
}

std::optional<std::string> DisplaySafeUrl::password() const {
    auto p = parse_url(raw_);
    if (p.userinfo.empty()) return std::nullopt;
    auto colon = p.userinfo.find(':');
    if (colon == std::string::npos) return std::nullopt;
    // Return everything after the colon
    return p.userinfo.substr(colon + 1);
}

std::optional<uint16_t> DisplaySafeUrl::port() const {
    auto port_str = parse_url(raw_).port_str;
    if (port_str.empty()) return std::nullopt;
    try {
        int p = std::stoi(port_str);
        if (p >= 0 && p <= 65535) return static_cast<uint16_t>(p);
    } catch (...) {}
    return std::nullopt;
}

std::string DisplaySafeUrl::path() const {
    return parse_url(raw_).path;
}

std::optional<std::string> DisplaySafeUrl::query() const {
    auto q = parse_url(raw_).query;
    if (q.empty()) return std::nullopt;
    return q;
}

std::optional<std::string> DisplaySafeUrl::fragment() const {
    auto f = parse_url(raw_).fragment;
    if (f.empty()) return std::nullopt;
    return f;
}

DisplaySafeUrl DisplaySafeUrl::join(std::string_view input) const {
    auto p = parse_url(raw_);

    // Simple join: if input has a scheme, parse it standalone
    if (input.find("://") != std::string_view::npos) {
        return parse(input);
    }

    // Build the base path
    std::string base;
    base += p.scheme;
    if (p.has_authority) {
        base += "://";
        if (!p.userinfo.empty()) {
            base += p.userinfo + "@";
        }
        base += p.host;
        if (!p.port_str.empty()) {
            base += ":" + p.port_str;
        }
    }

    // Handle path joining
    std::string new_path;
    if (input.starts_with('/')) {
        new_path = std::string(input);
    } else {
        // Get directory part of existing path
        std::string dir = p.path;
        auto last_slash = dir.rfind('/');
        if (last_slash != std::string::npos) {
            dir = dir.substr(0, last_slash);
        } else {
            dir = "";
        }
        if (!dir.empty() && !dir.ends_with('/')) {
            dir += '/';
        }
        new_path = dir + std::string(input);
    }

    base += new_path;
    return DisplaySafeUrl(base);
}

void DisplaySafeUrl::remove_credentials() {
    auto p = parse_url(raw_);
    if (is_ssh_git_username(p)) return;

    // Rebuild URL without credentials
    std::string result;
    result += p.scheme;
    if (p.has_authority) {
        result += "://";
        // username is kept empty, no @ needed unless there was one with no password
        result += p.host;
        if (!p.port_str.empty()) {
            result += ":" + p.port_str;
        }
    }
    result += p.path;
    if (!p.query.empty()) result += "?" + p.query;
    if (!p.fragment.empty()) result += "#" + p.fragment;

    raw_ = std::move(result);
}

DisplaySafeUrl DisplaySafeUrl::without_credentials() const {
    auto p = parse_url(raw_);
    if (p.userinfo.empty()) {
        return *this;
    }
    if (is_ssh_git_username(p)) {
        return *this;
    }

    std::string result;
    result += p.scheme;
    if (p.has_authority) {
        result += "://";
        // Keep git username in ssh URLs if applicable
        if (is_ssh_git_username(p)) {
            result += p.userinfo + "@";
        }
        // For other URLs, check if only username (no password) — drop entirely
        result += p.host;
        if (!p.port_str.empty()) {
            result += ":" + p.port_str;
        }
    }
    result += p.path;
    if (!p.query.empty()) result += "?" + p.query;
    if (!p.fragment.empty()) result += "#" + p.fragment;

    return DisplaySafeUrl(std::move(result));
}

std::string DisplaySafeUrl::to_redacted_string() const {
    auto p = parse_url(raw_);

    std::string result;
    result += p.scheme;
    result += ":";

    if (p.has_authority) {
        result += "//";

        auto user = username();
        auto pass = password();

        if (user.has_value() && !user->empty() && pass.has_value()) {
            result += *user + ":****@";
        } else if (user.has_value() && !user->empty() && is_ssh_git_username(p)) {
            result += *user + "@";
        } else if (user.has_value() && !user->empty()) {
            result += "****@";
        } else if (pass.has_value()) {
            result += ":****@";
        }

        result += p.host;

        if (!p.port_str.empty()) {
            result += ":" + p.port_str;
        }
    }

    result += p.path;

    if (!p.query.empty()) {
        // Redact sensitive query parameters
        auto pairs = parse_query_pairs(p.query);
        bool redacted = false;
        std::ostringstream qs;
        for (std::size_t i = 0; i < pairs.size(); ++i) {
            if (i > 0) qs << "&";
            if (is_sensitive_query_parameter(pairs[i].first)) {
                qs << percent_encode(pairs[i].first) << "=****";
                redacted = true;
            } else {
                qs << percent_encode(pairs[i].first) << "=" << percent_encode(pairs[i].second);
            }
        }
        if (redacted) {
            result += "?" + qs.str();
        } else {
            result += "?" + p.query;
        }
    }

    if (!p.fragment.empty()) {
        result += "#" + p.fragment;
    }

    return result;
}

} // namespace yv
