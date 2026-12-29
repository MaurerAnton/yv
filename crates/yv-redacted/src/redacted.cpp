#include "yv/redacted.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace yv {

// ── Sensitive query parameters (full parity with uv-redacted) ─────────────

static constexpr std::string_view SENSITIVE_QUERY_PARAMETERS[] = {
    "sig",
    "Signature",
    "X-Amz-Credential",
    "X-Amz-Security-Token",
    "X-Amz-Signature",
    "X-Goog-Credential",
    "X-Goog-Signature",
};

static bool is_sensitive_query_parameter(std::string_view key) {
    for (auto sensitive : SENSITIVE_QUERY_PARAMETERS) {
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

// ── Helpers ───────────────────────────────────────────────────────────────

static std::string to_ascii_lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static std::string percent_decode_impl(std::string_view s, bool plus_as_space) {
    std::string result;
    result.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hex_val(s[i + 1]);
            int lo = hex_val(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                result.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        } else if (plus_as_space && s[i] == '+') {
            result.push_back(' ');
            continue;
        }
        result.push_back(s[i]);
    }
    return result;
}

static std::string percent_decode_path(std::string_view s) {
    return percent_decode_impl(s, false);
}

static std::string form_decode(std::string_view s) {
    return percent_decode_impl(s, true);
}

static std::string percent_encode_generic(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string result;
    result.reserve(s.size());
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            result.push_back(static_cast<char>(c));
        } else {
            result.push_back('%');
            result.push_back(kHex[c >> 4]);
            result.push_back(kHex[c & 0x0F]);
        }
    }
    return result;
}

static std::string form_encode(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string result;
    result.reserve(s.size());
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '*' || c == '-' || c == '.' || c == '_') {
            result.push_back(static_cast<char>(c));
        } else if (c == ' ') {
            result.push_back('+');
        } else {
            result.push_back('%');
            result.push_back(kHex[c >> 4]);
            result.push_back(kHex[c & 0x0F]);
        }
    }
    return result;
}

/// Percent-encode a URL path component (preserving '/' if preserve_slash=true).
static std::string encode_path_component(std::string_view s, bool preserve_slash) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~' ||
            c == '!' || c == '$' || c == '&' || c == '\'' || c == '(' || c == ')' ||
            c == '*' || c == '+' || c == ',' || c == ';' || c == '=' || c == ':' || c == '@' ||
            (preserve_slash && c == '/')) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

static std::string encode_userinfo_component(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~' ||
            c == '!' || c == '$' || c == '&' || c == '\'' || c == '(' || c == ')' ||
            c == '*' || c == '+' || c == ',' || c == ';' || c == '=' || c == ':' || c == '%') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

static std::string encode_fragment_component(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c <= 0x20 || c == '"' || c == '<' || c == '>' || c == '`' || c >= 0x7F) {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

// ── credential-like pattern detection (identical to uv-redacted) ──────────

bool has_credential_like_pattern(std::string_view s) {
    std::size_t pos = 0;
    while (pos < s.size()) {
        auto colon_pos = s.find(':', pos);
        if (colon_pos == std::string_view::npos) break;

        std::string_view after = s.substr(colon_pos + 1);
        // Colons followed by "//" indicate a URL scheme (e.g., nested proxy URL).
        if (after.starts_with("//")) {
            pos = colon_pos + 1;
            continue;
        }
        if (after.find('@') != std::string_view::npos) {
            return true;
        }
        pos = colon_pos + 1;
    }
    return false;
}

// ── Scheme / Host / Path helpers ──────────────────────────────────────────

static bool is_valid_scheme_char(char c, bool first) {
    unsigned char uc = static_cast<unsigned char>(c);
    if (first) return std::isalpha(uc) != 0;
    return std::isalnum(uc) != 0 || c == '+' || c == '-' || c == '.';
}

static bool is_special_scheme(std::string_view scheme) {
    return scheme == "http" || scheme == "https" || scheme == "ws" || scheme == "wss" ||
           scheme == "ftp" || scheme == "file";
}

static bool is_ssh_git_username(const DisplaySafeUrl::Parts& p) {
    if (p.scheme != "ssh" && p.scheme != "git+ssh" && p.scheme != "git+https") return false;
    if (p.username.value_or("") != "git") return false;
    if (p.password.has_value()) return false;
    return true;
}

/// Remove dot-segments from a hierarchical path per RFC 3986 §5.2.4.
static std::string remove_dot_segments(std::string_view input) {
    if (input.empty()) return {};
    std::vector<std::string> output;
    bool leading_slash = (input.front() == '/');
    std::string_view work = input;
    if (leading_slash) work.remove_prefix(1);

    bool trailing_slash = false;
    if (work.empty()) {
        // Input was "/"
        return "/";
    }

    std::size_t pos = 0;
    while (pos <= work.size()) {
        auto slash = work.find('/', pos);
        bool last = (slash == std::string_view::npos);
        std::string_view seg = last ? work.substr(pos) : work.substr(pos, slash - pos);

        if (seg == ".") {
            if (last) trailing_slash = true;
        } else if (seg == "..") {
            if (!output.empty()) output.pop_back();
            if (last) trailing_slash = true;
        } else {
            output.emplace_back(seg);
            if (last && seg.empty()) trailing_slash = true;
        }

        if (last) break;
        pos = slash + 1;
    }

    std::string result;
    if (leading_slash) result.push_back('/');
    for (std::size_t i = 0; i < output.size(); ++i) {
        if (i > 0) result.push_back('/');
        result += output[i];
    }
    if (trailing_slash && (result.empty() || result.back() != '/')) {
        result.push_back('/');
    }
    return result;
}

/// Validate IPv4 address strictly (four decimal octets 0-255).
static bool is_valid_ipv4(std::string_view host) {
    int parts = 0;
    std::size_t i = 0;
    while (i < host.size()) {
        int val = 0;
        int digits = 0;
        while (i < host.size() && std::isdigit(static_cast<unsigned char>(host[i]))) {
            val = val * 10 + (host[i] - '0');
            if (++digits > 3 || val > 255) return false;
            ++i;
        }
        if (digits == 0) return false;
        ++parts;
        if (i < host.size()) {
            if (host[i] != '.') return false;
            ++i;
            if (i == host.size()) return false;
        }
    }
    return parts == 4;
}

static bool is_valid_ipv6_inner(std::string_view s) {
    if (s.empty()) return false;
    int groups = 0;
    bool seen_double_colon = false;
    std::size_t i = 0;
    while (i < s.size()) {
        if (s[i] == ':') {
            if (seen_double_colon) return false;
            seen_double_colon = true;
            ++i;
            if (i < s.size() && s[i] == ':') return false;
            continue;
        }
        // Check for embedded IPv4 at end
        if (s.substr(i).find('.') != std::string_view::npos) {
            if (!is_valid_ipv4(s.substr(i))) return false;
            groups += 2;
            break;
        }
        int hex_digits = 0;
        while (i < s.size() && std::isxdigit(static_cast<unsigned char>(s[i]))) {
            ++hex_digits;
            ++i;
        }
        if (hex_digits == 0 || hex_digits > 4) return false;
        ++groups;
        if (i < s.size()) {
            if (s[i] != ':') return false;
            ++i;
            if (i < s.size() && s[i] == ':') {
                if (seen_double_colon) return false;
                seen_double_colon = true;
                ++i;
            }
        }
    }
    return seen_double_colon ? (groups <= 7) : (groups == 8);
}

// ── DisplaySafeUrl::parse_parts ───────────────────────────────────────────

DisplaySafeUrl::Parts DisplaySafeUrl::parse_parts(std::string_view input) {
    Parts parts;

    // Trim ASCII leading/trailing whitespace and remove tabs/newlines per WHATWG basic trimming.
    while (!input.empty() && static_cast<unsigned char>(input.front()) <= 0x20) input.remove_prefix(1);
    while (!input.empty() && static_cast<unsigned char>(input.back()) <= 0x20) input.remove_suffix(1);

    // 1. Scheme
    auto colon = input.find(':');
    if (colon == std::string_view::npos || colon == 0) {
        throw DisplaySafeUrlError("relative URL without a base", DisplaySafeUrlErrorKind::RelativeUrlWithoutBase);
    }
    for (std::size_t i = 0; i <= colon; ++i) {
        char c = input[i];
        if (i == colon) {
            if (!is_valid_scheme_char(c, i == 0)) {
                throw DisplaySafeUrlError("relative URL without a base", DisplaySafeUrlErrorKind::RelativeUrlWithoutBase);
            }
            break;
        }
        if (!is_valid_scheme_char(c, i == 0)) {
            throw DisplaySafeUrlError("relative URL without a base", DisplaySafeUrlErrorKind::RelativeUrlWithoutBase);
        }
    }
    parts.scheme = to_ascii_lower(input.substr(0, colon));
    std::string_view rest = input.substr(colon + 1);

    // Special handling for "file" scheme: normalize file://host/path or file:/path or file:path
    bool special = is_special_scheme(parts.scheme);
    bool starts_slashes = rest.starts_with("//");

    if (parts.scheme == "file") {
        parts.has_authority = true;
        if (starts_slashes) {
            rest.remove_prefix(2);
            // Authority ends at first '/', '?', '#'
            auto auth_end = rest.find_first_of("/?#\\");
            std::string_view auth = (auth_end == std::string_view::npos) ? rest : rest.substr(0, auth_end);
            if (!auth.empty()) {
                parts.host = to_ascii_lower(auth);
            } else {
                parts.host = std::nullopt;
            }
            rest = (auth_end == std::string_view::npos) ? std::string_view{} : rest.substr(auth_end);
        } else {
            parts.host = std::nullopt;
        }
        // Normalize Windows drive letter in file path (c:/...)
        if (rest.size() >= 2 && std::isalpha(static_cast<unsigned char>(rest[0])) && rest[1] == ':') {
            if (rest.size() == 2 || rest[2] == '/') {
                char drive = static_cast<char>(std::tolower(static_cast<unsigned char>(rest[0])));
                parts.path = std::string(1, drive) + std::string(rest.substr(1));
                rest = {};
                // Re-parse query/fragment from path if any
                auto q = parts.path.find('?');
                auto h = parts.path.find('#');
                if (q != std::string::npos || h != std::string::npos) {
                    // handled below by splitting
                }
            }
        }
    } else if (starts_slashes) {
        parts.has_authority = true;
        rest.remove_prefix(2);

        // Authority spans until '/', '?', '#'
        auto auth_end = rest.find_first_of("/?#");
        std::string_view authority = (auth_end == std::string_view::npos) ? rest : rest.substr(0, auth_end);
        rest = (auth_end == std::string_view::npos) ? std::string_view{} : rest.substr(auth_end);

        // Split userinfo@hostport
        auto at_pos = authority.rfind('@');
        if (at_pos != std::string_view::npos) {
            std::string_view userinfo = authority.substr(0, at_pos);
            authority = authority.substr(at_pos + 1);
            auto uc = userinfo.find(':');
            if (uc == std::string_view::npos) {
                parts.username = std::string(userinfo);
            } else {
                parts.username = std::string(userinfo.substr(0, uc));
                parts.password = std::string(userinfo.substr(uc + 1));
            }
        }

        // Split host:port
        if (authority.empty()) {
            if (special || parts.scheme == "git+https" || parts.scheme == "git+http") {
                throw DisplaySafeUrlError("empty host", DisplaySafeUrlErrorKind::EmptyHost);
            }
        } else if (authority.front() == '[') {
            // IPv6 literal
            auto rb = authority.find(']');
            if (rb == std::string_view::npos) {
                throw DisplaySafeUrlError("invalid IPv6 address", DisplaySafeUrlErrorKind::InvalidIpv6Address);
            }
            std::string_view inner = authority.substr(1, rb - 1);
            if (!is_valid_ipv6_inner(inner)) {
                throw DisplaySafeUrlError("invalid IPv6 address", DisplaySafeUrlErrorKind::InvalidIpv6Address);
            }
            parts.host = "[" + to_ascii_lower(inner) + "]";
            std::string_view after = authority.substr(rb + 1);
            if (!after.empty()) {
                if (after.front() != ':') {
                    throw DisplaySafeUrlError("invalid port number", DisplaySafeUrlErrorKind::InvalidPort);
                }
                std::string_view port_sv = after.substr(1);
                if (!port_sv.empty()) {
                    if (port_sv.size() > 5 || !std::all_of(port_sv.begin(), port_sv.end(),
                                                            [](unsigned char c) { return std::isdigit(c); })) {
                        throw DisplaySafeUrlError("invalid port number", DisplaySafeUrlErrorKind::InvalidPort);
                    }
                    int port_val = std::stoi(std::string(port_sv));
                    if (port_val > 65535) {
                        throw DisplaySafeUrlError("invalid port number", DisplaySafeUrlErrorKind::InvalidPort);
                    }
                    parts.port = static_cast<uint16_t>(port_val);
                }
            }
        } else {
            auto colon_pos = authority.rfind(':');
            std::string_view host_sv = authority;
            if (colon_pos != std::string_view::npos) {
                host_sv = authority.substr(0, colon_pos);
                std::string_view port_sv = authority.substr(colon_pos + 1);
                if (!port_sv.empty()) {
                    if (port_sv.size() > 5 || !std::all_of(port_sv.begin(), port_sv.end(),
                                                            [](unsigned char c) { return std::isdigit(c); })) {
                        throw DisplaySafeUrlError("invalid port number", DisplaySafeUrlErrorKind::InvalidPort);
                    }
                    int port_val = std::stoi(std::string(port_sv));
                    if (port_val > 65535) {
                        throw DisplaySafeUrlError("invalid port number", DisplaySafeUrlErrorKind::InvalidPort);
                    }
                    parts.port = static_cast<uint16_t>(port_val);
                }
            }
            if (host_sv.empty()) {
                if (special || parts.scheme == "git+https" || parts.scheme == "git+http") {
                    throw DisplaySafeUrlError("empty host", DisplaySafeUrlErrorKind::EmptyHost);
                }
                parts.host = std::nullopt;
            } else {
                // Validate IPv4-looking hosts
                bool looks_like_ipv4 = true;
                for (char c : host_sv) {
                    if (!std::isdigit(static_cast<unsigned char>(c)) && c != '.') {
                        looks_like_ipv4 = false;
                        break;
                    }
                }
                if (looks_like_ipv4 && !host_sv.empty() &&
                    std::isdigit(static_cast<unsigned char>(host_sv.front()))) {
                    if (!is_valid_ipv4(host_sv)) {
                        throw DisplaySafeUrlError("invalid IPv4 address", DisplaySafeUrlErrorKind::InvalidIpv4Address);
                    }
                }
                parts.host = to_ascii_lower(host_sv);
            }
        }

        // Drop default port for known schemes (http:80, https:443, ws:80, wss:443, ftp:21)
        auto def = default_port_for_scheme(parts.scheme);
        if (parts.port && def && *parts.port == *def) {
            parts.port.reset();
        }
    } else if (special) {
        // Special scheme without // (e.g., https:foo) — treat as hierarchical host unless opaque git+ scheme
        if (parts.scheme == "http" || parts.scheme == "https") {
            // WHATWG parses "https:foo" as "https://foo/" if foo doesn't start with /
            if (rest.starts_with('/')) {
                parts.has_authority = false;
            } else {
                parts.has_authority = true;
                auto auth_end = rest.find_first_of("/?#");
                std::string_view host_sv = (auth_end == std::string_view::npos) ? rest : rest.substr(0, auth_end);
                if (!host_sv.empty()) {
                    parts.host = to_ascii_lower(host_sv);
                }
                rest = (auth_end == std::string_view::npos) ? std::string_view{} : rest.substr(auth_end);
            }
        }
    } else {
        // Non-special scheme without //:
        // - If scheme contains '+' (like git+https:foo), and rest starts with '//'? Already handled.
        // - Otherwise opaque/cannot-be-a-base if no leading '/'
        if (!rest.starts_with('/')) {
            parts.cannot_be_a_base = true;
        }
    }

    // 2. Path, Query, Fragment from `rest` (for non-file drive-special handled paths we also check)
    std::string_view path_query_frag = rest;
    if (parts.scheme == "file" && parts.path.empty()) {
        // rest still holds path?query#fragment
        // Normalize path for file URLs
        bool starts_slash = path_query_frag.starts_with('/');
        auto qpos = path_query_frag.find('?');
        auto hpos = path_query_frag.find('#');
        auto pe = std::min(qpos, hpos);
        std::string_view path_only = (pe == std::string_view::npos) ? path_query_frag : path_query_frag.substr(0, pe);
        std::string_view tail = (pe == std::string_view::npos) ? std::string_view{} : path_query_frag.substr(pe);
        std::string norm_path = remove_dot_segments(path_only);
        if (starts_slash && (norm_path.empty() || norm_path.front() != '/')) {
            norm_path.insert(norm_path.begin(), '/');
        }
        parts.path = std::move(norm_path);
        path_query_frag = tail;
    } else if (parts.cannot_be_a_base) {
        // Split opaque path from ? and #
        auto qpos = path_query_frag.find('?');
        auto hpos = path_query_frag.find('#');
        auto pe = std::min(qpos, hpos);
        parts.path = std::string((pe == std::string_view::npos) ? path_query_frag : path_query_frag.substr(0, pe));
        path_query_frag = (pe == std::string_view::npos) ? std::string_view{} : path_query_frag.substr(pe);
    } else {
        // Hierarchical path
        auto qpos = path_query_frag.find('?');
        auto hpos = path_query_frag.find('#');
        auto pe = std::min(qpos, hpos);
        std::string_view raw_path = (pe == std::string_view::npos) ? path_query_frag : path_query_frag.substr(0, pe);
        path_query_frag = (pe == std::string_view::npos) ? std::string_view{} : path_query_frag.substr(pe);

        std::string norm_path = remove_dot_segments(raw_path);
        if (parts.has_authority || special) {
            if (norm_path.empty()) {
                norm_path = "/";
            } else if (norm_path.front() != '/') {
                norm_path.insert(norm_path.begin(), '/');
            }
        }
        // Strip credentials ambiguity check doesn't modify path; keep as-is.
        parts.path = std::move(norm_path);
    }

    // 3. Query
    if (!path_query_frag.empty() && path_query_frag.front() == '?') {
        path_query_frag.remove_prefix(1);
        auto hpos = path_query_frag.find('#');
        if (hpos == std::string_view::npos) {
            parts.query = std::string(path_query_frag);
            path_query_frag = {};
        } else {
            parts.query = std::string(path_query_frag.substr(0, hpos));
            path_query_frag = path_query_frag.substr(hpos);
        }
    }

    // 4. Fragment
    if (!path_query_frag.empty() && path_query_frag.front() == '#') {
        parts.fragment = std::string(path_query_frag.substr(1));
    }

    // For special schemes with authority, path must start with '/'
    if (parts.has_authority && parts.path.empty()) {
        parts.path = "/";
    }

    return parts;
}

std::optional<uint16_t> DisplaySafeUrl::default_port_for_scheme(std::string_view scheme) {
    if (scheme == "http" || scheme == "ws" || scheme == "git+http") return 80;
    if (scheme == "https" || scheme == "wss" || scheme == "git+https") return 443;
    if (scheme == "ftp") return 21;
    return std::nullopt;
}

// ── Serialization ─────────────────────────────────────────────────────────

std::string DisplaySafeUrl::serialize(const Parts& p) {
    std::string out;
    out += p.scheme;
    out += ':';

    if (p.has_authority) {
        out += "//";
        if (p.username.has_value() || p.password.has_value()) {
            if (p.username.has_value()) out += *p.username;
            if (p.password.has_value()) {
                out += ':';
                out += *p.password;
            }
            out += '@';
        }
        if (p.host.has_value()) {
            out += *p.host;
        }
        if (p.port.has_value()) {
            out += ':';
            out += std::to_string(*p.port);
        }
    }

    out += p.path;

    if (p.query.has_value()) {
        out += '?';
        out += *p.query;
    }
    if (p.fragment.has_value()) {
        out += '#';
        out += *p.fragment;
    }
    return out;
}

// ── Constructors / Factories ──────────────────────────────────────────────

DisplaySafeUrl::DisplaySafeUrl(std::string raw) : raw_(std::move(raw)) {
    parts_ = parse_parts(raw_);
    raw_ = serialize(parts_);
}

void DisplaySafeUrl::rebuild_from(const Parts& parts) {
    parts_ = parts;
    raw_ = serialize(parts_);
}

DisplaySafeUrl DisplaySafeUrl::parse_internal(std::string_view input, bool reject_ambiguous) {
    // First parse raw parts to validate URL
    Parts p = parse_parts(input);

    // Ambiguity check identical to uv_redacted::SafeUrl::parse
    if (reject_ambiguous) {
        std::string scheme = p.scheme;
        if (scheme != "file" && !scheme.ends_with("+file")) {
            if (!p.password.has_value()) {
                bool path_has = has_credential_like_pattern(p.path);
                bool frag_has = p.fragment.has_value() && has_credential_like_pattern(*p.fragment);

                if (path_has || frag_has) {
                    auto col_pos = input.find(':');
                    auto at_pos = input.rfind('@');
                    std::string redacted;
                    if (col_pos != std::string_view::npos && at_pos != std::string_view::npos) {
                        redacted = std::string(input.substr(0, col_pos + 1)) + "***" +
                                   std::string(input.substr(at_pos));
                    } else {
                        redacted = std::string(input);
                    }
                    throw DisplaySafeUrlError(
                        "ambiguous user/pass authority in URL (not percent-encoded?): " + redacted,
                        DisplaySafeUrlErrorKind::AmbiguousAuthority);
                }
            }
        }
    }

    std::string serialized = serialize(p);
    DisplaySafeUrl result(std::move(serialized));
    result.parts_ = std::move(p);
    return result;
}

DisplaySafeUrl DisplaySafeUrl::parse(std::string_view input) {
    return parse_internal(input, true);
}

DisplaySafeUrl DisplaySafeUrl::parse_relaxed(std::string_view input) {
    return parse_internal(input, false);
}

DisplaySafeUrl DisplaySafeUrl::from_raw(std::string raw) {
    return DisplaySafeUrl(std::move(raw));
}

std::optional<DisplaySafeUrl> DisplaySafeUrl::from_file_path(const std::filesystem::path& path) {
    if (!path.is_absolute()) {
        return std::nullopt;
    }
    std::string generic = path.generic_string();
    // On Windows, paths like C:/foo should become file:///C:/foo
    std::string url = "file://";
    if (!generic.starts_with('/')) {
        url += '/';
    }
    url += encode_path_component(generic, true);
    try {
        return parse(url);
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<DisplaySafeUrl> DisplaySafeUrl::from_directory_path(const std::filesystem::path& path) {
    auto file_url = from_file_path(path);
    if (!file_url) return std::nullopt;
    if (!file_url->parts_.path.empty() && file_url->parts_.path.back() != '/') {
        file_url->parts_.path.push_back('/');
        file_url->raw_ = serialize(file_url->parts_);
    }
    return file_url;
}

std::optional<std::filesystem::path> DisplaySafeUrl::to_file_path() const {
    if (parts_.scheme != "file") return std::nullopt;
    if (parts_.host.has_value() && !parts_.host->empty() && *parts_.host != "localhost") {
        return std::nullopt;
    }
    std::string decoded = percent_decode_path(parts_.path);
    if (decoded.empty()) return std::nullopt;
#ifdef _WIN32
    // Windows: /C:/foo -> C:/foo
    if (decoded.size() >= 3 && decoded[0] == '/' &&
        std::isalpha(static_cast<unsigned char>(decoded[1])) && decoded[2] == ':') {
        decoded.erase(0, 1);
    }
    std::filesystem::path out(decoded);
    return out;
#else
    if (decoded.front() != '/') return std::nullopt;
    return std::filesystem::path(decoded);
#endif
}

// ── Component accessors ───────────────────────────────────────────────────

std::string DisplaySafeUrl::scheme() const {
    return parts_.scheme;
}

std::string DisplaySafeUrl::authority() const {
    if (!parts_.has_authority) return "";
    std::string out;
    if (parts_.username.has_value() || parts_.password.has_value()) {
        if (parts_.username.has_value()) out += *parts_.username;
        if (parts_.password.has_value()) {
            out += ':';
            out += *parts_.password;
        }
        out += '@';
    }
    if (parts_.host.has_value()) out += *parts_.host;
    if (parts_.port.has_value()) {
        out += ':';
        out += std::to_string(*parts_.port);
    }
    return out;
}

std::string DisplaySafeUrl::host() const {
    return parts_.host.value_or("");
}

std::optional<std::string> DisplaySafeUrl::host_str() const {
    return parts_.host;
}

bool DisplaySafeUrl::has_host() const {
    return parts_.host.has_value() && !parts_.host->empty();
}

bool DisplaySafeUrl::has_authority() const {
    return parts_.has_authority;
}

bool DisplaySafeUrl::cannot_be_a_base() const {
    return parts_.cannot_be_a_base;
}

std::optional<std::string> DisplaySafeUrl::username() const {
    return parts_.username;
}

std::optional<std::string> DisplaySafeUrl::password() const {
    return parts_.password;
}

std::optional<uint16_t> DisplaySafeUrl::port() const {
    return parts_.port;
}

std::optional<uint16_t> DisplaySafeUrl::default_port() const {
    return default_port_for_scheme(parts_.scheme);
}

std::optional<uint16_t> DisplaySafeUrl::port_or_known_default() const {
    if (parts_.port.has_value()) return parts_.port;
    return default_port_for_scheme(parts_.scheme);
}

std::string DisplaySafeUrl::path() const {
    return parts_.path;
}

std::optional<std::vector<std::string>> DisplaySafeUrl::path_segments() const {
    if (parts_.cannot_be_a_base) return std::nullopt;
    std::vector<std::string> segs;
    std::string_view p = parts_.path;
    if (!p.empty() && p.front() == '/') p.remove_prefix(1);
    if (p.empty()) return segs;
    std::size_t pos = 0;
    while (pos <= p.size()) {
        auto slash = p.find('/', pos);
        if (slash == std::string_view::npos) {
            segs.emplace_back(p.substr(pos));
            break;
        }
        segs.emplace_back(p.substr(pos, slash - pos));
        pos = slash + 1;
        if (pos == p.size()) {
            segs.emplace_back("");
            break;
        }
    }
    return segs;
}

std::optional<std::string> DisplaySafeUrl::query() const {
    return parts_.query;
}

std::vector<std::pair<std::string, std::string>> DisplaySafeUrl::query_pairs() const {
    std::vector<std::pair<std::string, std::string>> pairs;
    if (!parts_.query.has_value() || parts_.query->empty()) return pairs;
    std::string_view q = *parts_.query;
    std::size_t pos = 0;
    while (pos < q.size()) {
        auto amp = q.find('&', pos);
        std::string_view pair = (amp == std::string_view::npos)
            ? q.substr(pos)
            : q.substr(pos, amp - pos);
        if (!pair.empty()) {
            auto eq = pair.find('=');
            if (eq == std::string_view::npos) {
                pairs.emplace_back(form_decode(pair), std::string{});
            } else {
                pairs.emplace_back(form_decode(pair.substr(0, eq)),
                                   form_decode(pair.substr(eq + 1)));
            }
        }
        if (amp == std::string_view::npos) break;
        pos = amp + 1;
    }
    return pairs;
}

std::optional<std::string> DisplaySafeUrl::fragment() const {
    return parts_.fragment;
}

bool DisplaySafeUrl::has_credentials() const {
    return (parts_.username.has_value() && !parts_.username->empty()) ||
           parts_.password.has_value();
}

bool DisplaySafeUrl::is_file() const { return parts_.scheme == "file"; }
bool DisplaySafeUrl::is_http() const { return parts_.scheme == "http" || parts_.scheme == "git+http"; }
bool DisplaySafeUrl::is_https() const { return parts_.scheme == "https" || parts_.scheme == "git+https"; }

// ── Mutators ──────────────────────────────────────────────────────────────

void DisplaySafeUrl::set_fragment(std::optional<std::string_view> fragment) {
    if (!fragment.has_value()) {
        parts_.fragment.reset();
    } else {
        parts_.fragment = encode_fragment_component(*fragment);
    }
    raw_ = serialize(parts_);
}

void DisplaySafeUrl::set_query(std::optional<std::string_view> query) {
    if (!query.has_value()) {
        parts_.query.reset();
    } else {
        parts_.query = std::string(*query);
    }
    raw_ = serialize(parts_);
}

void DisplaySafeUrl::set_path(std::string_view path) {
    if (parts_.cannot_be_a_base) {
        parts_.path = std::string(path);
    } else {
        std::string norm = remove_dot_segments(path);
        if (parts_.has_authority && (norm.empty() || norm.front() != '/')) {
            norm.insert(norm.begin(), '/');
        }
        parts_.path = std::move(norm);
    }
    raw_ = serialize(parts_);
}

bool DisplaySafeUrl::set_username(std::string_view username) {
    if (!parts_.has_authority || parts_.host == std::nullopt && !parts_.has_authority) {
        if (!parts_.has_authority) return false;
    }
    if (parts_.scheme == "file") return false;
    if (username.empty()) {
        parts_.username.reset();
    } else {
        parts_.username = encode_userinfo_component(username);
    }
    raw_ = serialize(parts_);
    return true;
}

bool DisplaySafeUrl::set_password(std::optional<std::string_view> password) {
    if (!parts_.has_authority) return false;
    if (parts_.scheme == "file") return false;
    if (!password.has_value()) {
        parts_.password.reset();
    } else {
        parts_.password = encode_userinfo_component(*password);
    }
    raw_ = serialize(parts_);
    return true;
}

void DisplaySafeUrl::clear_path_segments() {
    if (parts_.cannot_be_a_base) return;
    parts_.path = "/";
    raw_ = serialize(parts_);
}

void DisplaySafeUrl::pop_if_empty_path_segment() {
    if (parts_.cannot_be_a_base) return;
    if (!parts_.path.empty() && parts_.path.back() == '/') {
        parts_.path.pop_back();
        raw_ = serialize(parts_);
    }
}

void DisplaySafeUrl::pop_path_segment() {
    if (parts_.cannot_be_a_base) return;
    auto slash = parts_.path.rfind('/');
    if (slash != std::string::npos) {
        parts_.path.resize(slash);
    } else {
        parts_.path.clear();
    }
    raw_ = serialize(parts_);
}

void DisplaySafeUrl::push_path_segment(std::string_view segment) {
    if (parts_.cannot_be_a_base) return;
    if (parts_.path.empty() || parts_.path.back() != '/') {
        parts_.path.push_back('/');
    }
    parts_.path += encode_path_component(segment, false);
    raw_ = serialize(parts_);
}

void DisplaySafeUrl::append_query_pair(std::string_view name, std::string_view value) {
    std::string encoded = form_encode(name) + "=" + form_encode(value);
    if (!parts_.query.has_value() || parts_.query->empty()) {
        parts_.query = std::move(encoded);
    } else {
        *parts_.query += "&" + encoded;
    }
    raw_ = serialize(parts_);
}

void DisplaySafeUrl::remove_credentials() {
    if (is_ssh_git_username(parts_)) return;
    parts_.username.reset();
    parts_.password.reset();
    raw_ = serialize(parts_);
}

DisplaySafeUrl DisplaySafeUrl::without_credentials() const {
    if (!has_credentials() && !parts_.username.has_value() && !parts_.password.has_value()) {
        return *this;
    }
    if (is_ssh_git_username(parts_)) {
        return *this;
    }
    DisplaySafeUrl copy = *this;
    copy.remove_credentials();
    return copy;
}

// ── Join (RFC 3986 §5.2 relative resolution) ──────────────────────────────

DisplaySafeUrl DisplaySafeUrl::join(std::string_view input) const {
    if (input.empty()) {
        // Same document without fragment
        Parts res = parts_;
        res.fragment.reset();
        return parse_internal(serialize(res), false);
    }

    // Any leading/trailing whitespace removed
    while (!input.empty() && static_cast<unsigned char>(input.front()) <= 0x20) input.remove_prefix(1);
    while (!input.empty() && static_cast<unsigned char>(input.back()) <= 0x20) input.remove_suffix(1);
    if (input.empty()) {
        Parts res = parts_;
        res.fragment.reset();
        return parse_internal(serialize(res), false);
    }

    // Check if input has its own scheme
    auto colon = input.find(':');
    if (colon != std::string_view::npos && colon > 0) {
        bool valid = true;
        for (std::size_t i = 0; i <= colon; ++i) {
            if (!is_valid_scheme_char(input[i], i == 0)) { valid = false; break; }
        }
        if (valid) {
            return parse_internal(input, false);
        }
    }

    // Protocol-relative reference: //host/path
    if (input.starts_with("//")) {
        std::string combined = parts_.scheme + ":" + std::string(input);
        return parse_internal(combined, false);
    }

    // Split input into path, query, fragment
    std::string_view path_part = input;
    std::optional<std::string> new_query;
    std::optional<std::string> new_fragment;

    auto hpos = path_part.find('#');
    if (hpos != std::string_view::npos) {
        new_fragment = std::string(path_part.substr(hpos + 1));
        path_part = path_part.substr(0, hpos);
    }
    auto qpos = path_part.find('?');
    if (qpos != std::string_view::npos) {
        new_query = std::string(path_part.substr(qpos + 1));
        path_part = path_part.substr(0, qpos);
    }

    Parts res = parts_;
    res.fragment = new_fragment;

    // Absolute path reference
    if (path_part.starts_with('/')) {
        res.path = remove_dot_segments(path_part);
        res.query = new_query;
        return parse_internal(serialize(res), false);
    }

    // Relative path reference
    if (path_part.empty()) {
        if (!new_query.has_value()) {
            res.query = parts_.query;
        } else {
            res.query = new_query;
        }
        return parse_internal(serialize(res), false);
    }

    // Merge base path directory + relative path
    std::string merged;
    if (parts_.has_authority && parts_.path.empty()) {
        merged = "/" + std::string(path_part);
    } else {
        auto slash = parts_.path.rfind('/');
        if (slash != std::string::npos) {
            merged = parts_.path.substr(0, slash + 1) + std::string(path_part);
        } else {
            merged = std::string(path_part);
        }
    }
    res.path = remove_dot_segments(merged);
    res.query = new_query;
    return parse_internal(serialize(res), false);
}

// ── File path conversions ─────────────────────────────────────────────────

// ── Redaction & display ───────────────────────────────────────────────────

std::string DisplaySafeUrl::to_redacted_string() const {
    const Parts& p = parts_;
    std::string out;
    out += p.scheme;
    out += ':';

    if (p.has_authority) {
        out += "//";

        bool has_user = p.username.has_value() && !p.username->empty();
        bool has_pass = p.password.has_value();

        if (has_pass) {
            if (has_user) {
                out += *p.username;
            }
            out += ":****@";
        } else if (has_user) {
            if (is_ssh_git_username(p)) {
                out += *p.username + "@";
            } else {
                out += "****@";
            }
        }

        if (p.host.has_value()) out += *p.host;
        if (p.port.has_value()) {
            out += ':';
            out += std::to_string(*p.port);
        }
    }

    out += p.path;

    if (p.query.has_value()) {
        auto pairs = query_pairs();
        bool any_redacted = false;
        for (const auto& [k, v] : pairs) {
            if (is_sensitive_query_parameter(k)) {
                any_redacted = true;
                break;
            }
        }
        if (any_redacted) {
            out += '?';
            for (std::size_t i = 0; i < pairs.size(); ++i) {
                if (i > 0) out += '&';
                out += form_encode(pairs[i].first);
                out += '=';
                if (is_sensitive_query_parameter(pairs[i].first)) {
                    out += "****";
                } else {
                    out += form_encode(pairs[i].second);
                }
            }
        } else {
            out += '?';
            out += *p.query;
        }
    }

    if (p.fragment.has_value()) {
        out += '#';
        out += *p.fragment;
    }

    return out;
}

std::string DisplaySafeUrl::redact_in(std::string_view message) const {
    std::string redacted = to_redacted_string();
    std::string result(message);
    if (raw_ == redacted || raw_.empty()) return result;
    std::size_t pos = 0;
    while ((pos = result.find(raw_, pos)) != std::string::npos) {
        result.replace(pos, raw_.size(), redacted);
        pos += redacted.size();
    }
    return result;
}

} // namespace yv
