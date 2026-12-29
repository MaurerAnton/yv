#include "yv/auth.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <toml.hpp>
#include <unistd.h>
#include <vector>

namespace yv::auth {

// ============================================================
// Base64 helpers
// ============================================================

std::string base64_encode(std::string_view input) {
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((input.size() + 2) / 3) * 4);
    for (std::size_t i = 0; i < input.size(); i += 3) {
        uint32_t tri = 0;
        int rem = static_cast<int>(input.size() - i);
        tri |= static_cast<uint8_t>(input[i]) << 16;
        if (rem > 1) tri |= static_cast<uint8_t>(input[i + 1]) << 8;
        if (rem > 2) tri |= static_cast<uint8_t>(input[i + 2]);
        out.push_back(kTable[(tri >> 18) & 0x3F]);
        out.push_back(kTable[(tri >> 12) & 0x3F]);
        if (rem > 1) out.push_back(kTable[(tri >> 6) & 0x3F]);
        else out.push_back('=');
        if (rem > 2) out.push_back(kTable[tri & 0x3F]);
        else out.push_back('=');
    }
    return out;
}

std::optional<std::string> base64_decode(std::string_view input) {
    auto val = [](unsigned char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        if (c == '=') return -2;
        return -1;
    };
    std::string out;
    out.reserve((input.size() * 3) / 4);
    uint32_t buf = 0;
    int bits = 0;
    for (unsigned char c : input) {
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
        int v = val(c);
        if (v == -1) return std::nullopt;
        if (v == -2) break;
        buf = (buf << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((buf >> bits) & 0xFF));
        }
    }
    return out;
}

std::string base64url_encode_no_pad(std::string_view input) {
    std::string b64 = base64_encode(input);
    for (char& c : b64) {
        if (c == '+') c = '-';
        else if (c == '/') c = '_';
    }
    while (!b64.empty() && b64.back() == '=') b64.pop_back();
    return b64;
}

std::optional<std::string> base64url_decode_no_pad(std::string_view input) {
    std::string s(input);
    for (char& c : s) {
        if (c == '-') c = '+';
        else if (c == '_') c = '/';
    }
    while (s.size() % 4 != 0) s.push_back('=');
    return base64_decode(s);
}

// ============================================================
// Helpers
// ============================================================

static std::string to_ascii_lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

static bool is_valid_utf8_str(std::string_view s) {
    const auto* p = reinterpret_cast<const uint8_t*>(s.data());
    std::size_t len = s.size();
    std::size_t i = 0;
    while (i < len) {
        uint8_t c = p[i];
        if (c <= 0x7F) {
            ++i;
        } else if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= len || (p[i + 1] & 0xC0) != 0x80) return false;
            uint32_t cp = ((c & 0x1F) << 6) | (p[i + 1] & 0x3F);
            if (cp < 0x80) return false;
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= len || (p[i + 1] & 0xC0) != 0x80 || (p[i + 2] & 0xC0) != 0x80) return false;
            uint32_t cp = ((c & 0x0F) << 12) | ((p[i + 1] & 0x3F) << 6) | (p[i + 2] & 0x3F);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= len || (p[i + 1] & 0xC0) != 0x80 ||
                (p[i + 2] & 0xC0) != 0x80 || (p[i + 3] & 0xC0) != 0x80) return false;
            uint32_t cp = ((c & 0x07) << 18) | ((p[i + 1] & 0x3F) << 12) |
                          ((p[i + 2] & 0x3F) << 6) | (p[i + 3] & 0x3F);
            if (cp < 0x10000 || cp > 0x10FFFF) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

static std::string percent_decode_utf8(std::string_view s, CredentialsFromUrlError::Kind err_kind) {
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
    if (!is_valid_utf8_str(out)) {
        if (err_kind == CredentialsFromUrlError::Kind::InvalidUsernameUtf8) {
            throw CredentialsFromUrlError(err_kind, "URL username contains invalid UTF-8");
        }
        throw CredentialsFromUrlError(err_kind, "URL password contains invalid UTF-8");
    }
    return out;
}

std::optional<std::string> find_header(const std::map<std::string, std::string>& headers,
                                       std::string_view name) {
    std::string target = to_ascii_lower(name);
    for (const auto& [k, v] : headers) {
        if (to_ascii_lower(k) == target) return v;
    }
    return std::nullopt;
}

std::string to_string(AuthPolicy policy) {
    switch (policy) {
        case AuthPolicy::Auto: return "auto";
        case AuthPolicy::Always: return "always";
        case AuthPolicy::Never: return "never";
    }
    return "auto";
}

std::ostream& operator<<(std::ostream& os, AuthPolicy policy) {
    return os << to_string(policy);
}

std::ostream& operator<<(std::ostream& os, const Service& service) {
    return os << service.to_string();
}

// ============================================================
// Credentials
// ============================================================

std::optional<std::string> Credentials::to_header_value() const {
    switch (_kind) {
        case Kind::Basic: {
            std::string combined = _username.value().value_or("");
            combined.push_back(':');
            if (!_password.empty()) combined += _password.str();
            return "Basic " + base64_encode(combined);
        }
        case Kind::Bearer:
            return "Bearer " + _token.as_string();
        case Kind::Header:
            return _header_value;
    }
    return std::nullopt;
}

std::optional<std::pair<std::string, std::string>> Credentials::to_http_header() const {
    switch (_kind) {
        case Kind::Basic:
        case Kind::Bearer: {
            auto v = to_header_value();
            if (!v) return std::nullopt;
            return std::make_pair(std::string("Authorization"), std::move(*v));
        }
        case Kind::Header: {
            if (_header_name.empty()) return std::nullopt;
            return std::make_pair(_header_name, _header_value);
        }
    }
    return std::nullopt;
}

void Credentials::apply_to_headers(std::map<std::string, std::string>& headers) const {
    if (auto h = to_http_header()) {
        // Replace any existing header with the same case-insensitive name
        std::string lower_name = to_ascii_lower(h->first);
        for (auto it = headers.begin(); it != headers.end();) {
            if (to_ascii_lower(it->first) == lower_name) {
                it = headers.erase(it);
            } else {
                ++it;
            }
        }
        headers[h->first] = h->second;
    }
}

std::string Credentials::redact() const {
    switch (_kind) {
        case Kind::Basic: {
            std::string u = _username.value().value_or("");
            if (!u.empty() && !_password.empty()) return u + ":****";
            if (!u.empty()) return "****";
            if (!_password.empty()) return ":****";
            return "";
        }
        case Kind::Bearer:
            return _token.empty() ? "" : "****";
        case Kind::Header:
            return _header_name + ": ****";
    }
    return "";
}

std::optional<Credentials> Credentials::from_url(const DisplaySafeUrl& url) {
    auto user_opt = url.username();
    auto pass_opt = url.password();
    if ((!user_opt.has_value() || user_opt->empty()) && !pass_opt.has_value()) {
        return std::nullopt;
    }

    std::optional<std::string> username;
    if (user_opt.has_value() && !user_opt->empty()) {
        username = percent_decode_utf8(*user_opt, CredentialsFromUrlError::Kind::InvalidUsernameUtf8);
    }

    std::optional<std::string> password;
    if (pass_opt.has_value()) {
        password = percent_decode_utf8(*pass_opt, CredentialsFromUrlError::Kind::InvalidPasswordUtf8);
    }

    return basic(std::move(username), std::move(password));
}

std::optional<Credentials> Credentials::from_url(std::string_view url) {
    try {
        auto parsed = DisplaySafeUrl::parse_relaxed(url);
        return from_url(parsed);
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<Credentials> Credentials::from_header_value(std::string_view header) {
    constexpr std::string_view kBasic = "Basic ";
    constexpr std::string_view kBearer = "Bearer ";

    if (header.starts_with(kBasic)) {
        auto decoded = base64_decode(header.substr(kBasic.size()));
        if (!decoded) return std::nullopt;
        auto colon = decoded->find(':');
        if (colon == std::string::npos) return std::nullopt;
        std::string user = decoded->substr(0, colon);
        std::string pass = decoded->substr(colon + 1);
        std::optional<std::string> u_opt = user.empty() ? std::nullopt : std::optional<std::string>(user);
        std::optional<std::string> p_opt = pass.empty() ? std::nullopt : std::optional<std::string>(pass);
        return basic(std::move(u_opt), std::move(p_opt));
    }

    if (header.starts_with(kBearer)) {
        return bearer(std::string(header.substr(kBearer.size())));
    }

    return std::nullopt;
}

std::optional<Credentials> Credentials::from_netrc(const yv::netrc::Netrc& nrc,
                                                   const DisplaySafeUrl& url,
                                                   std::optional<std::string_view> username) {
    auto host = url.host_str();
    if (!host.has_value() || host->empty()) return std::nullopt;

    auto* entry = nrc.find_or_default(*host);
    if (!entry) return std::nullopt;

    if (username.has_value() && *username != entry->login) {
        return std::nullopt;
    }

    return basic(entry->login, entry->password);
}

std::optional<Credentials> Credentials::from_netrc(std::string_view url, const class Netrc& netrc) {
    try {
        auto parsed = DisplaySafeUrl::parse_relaxed(url);
        auto host = parsed.host();
        if (host.empty()) return std::nullopt;
        if (auto entry = netrc.find(host)) {
            return basic(entry->login, entry->password);
        }
    } catch (...) {}
    return std::nullopt;
}

std::optional<Credentials> Credentials::from_env(std::string_view name) {
    std::string upper;
    upper.reserve(name.size());
    for (char c : name) {
        if (c == '-' || c == '.') upper.push_back('_');
        else upper.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    std::string u_var = "UV_INDEX_" + upper + "_USERNAME";
    std::string p_var = "UV_INDEX_" + upper + "_PASSWORD";

    const char* u_val = std::getenv(u_var.c_str());
    const char* p_val = std::getenv(p_var.c_str());
    if ((!u_val || u_val[0] == '\0') && (!p_val || p_val[0] == '\0')) {
        return std::nullopt;
    }
    std::optional<std::string> user = (u_val && u_val[0] != '\0')
        ? std::optional<std::string>(u_val)
        : std::nullopt;
    std::optional<std::string> pass = (p_val && p_val[0] != '\0')
        ? std::optional<std::string>(p_val)
        : std::nullopt;
    return basic(std::move(user), std::move(pass));
}

// ============================================================
// Authentication
// ============================================================

std::string Authentication::to_basic_header() const {
    auto u = _credentials.username().value_or("");
    auto p = _credentials.password_str().value_or("");
    return basic_auth_header(u, p);
}

std::string Authentication::to_bearer_header() const {
    return bearer_auth_header(_credentials.token().as_string());
}

// ============================================================
// Path prefix helpers (uv-auth/src/index.rs)
// ============================================================

std::optional<std::string_view> strip_path_prefix(std::string_view prefix, std::string_view path) {
    if (prefix == path) return std::string_view{""};

    if (!path.starts_with(prefix)) return std::nullopt;
    std::string_view suffix = path.substr(prefix.size());
    if (!prefix.empty() && prefix.back() == '/') {
        return suffix;
    }
    if (!suffix.empty() && suffix.front() == '/') {
        return suffix.substr(1);
    }
    return std::nullopt;
}

bool is_path_prefix(std::string_view prefix, std::string_view path) {
    return strip_path_prefix(prefix, path).has_value();
}

// ============================================================
// Realm & RealmRef
// ============================================================

Realm Realm::from_url(const DisplaySafeUrl& url) {
    std::optional<std::string> h;
    if (url.has_host()) h = url.host();
    return Realm(url.scheme(), std::move(h), url.port());
}

Realm Realm::from_url(std::string_view urlstr) {
    try {
        return from_url(DisplaySafeUrl::parse_relaxed(urlstr));
    } catch (...) {
        return Realm{};
    }
}

std::string Realm::to_string() const {
    std::string out = _scheme + "://" + _host.value_or("");
    if (_port.has_value()) {
        out += ":" + std::to_string(*_port);
    }
    return out;
}

bool Realm::is_subdomain_of(const Realm& other) const {
    if (other._scheme != _scheme) return false;
    if (other._port != _port) return false;
    if (!other._host.has_value() || !_host.has_value()) return false;

    const auto& self_host = *_host;
    const auto& other_host = *other._host;

    if (self_host.size() <= other_host.size()) return false;
    auto suffix = std::string_view(self_host).substr(self_host.size() - other_host.size());
    if (suffix != other_host) return false;
    return self_host[self_host.size() - other_host.size() - 1] == '.';
}

RealmRef RealmRef::from_url(const DisplaySafeUrl& url) {
    RealmRef ref;
    ref.scheme = url.scheme_view();
    ref.host = url.host_view();
    ref.port = url.port();
    return ref;
}

RealmRef RealmRef::from_realm(const Realm& realm) {
    RealmRef ref;
    ref.scheme = realm.scheme();
    if (realm.host()) ref.host = *realm.host();
    ref.port = realm.port();
    return ref;
}

bool RealmRef::is_subdomain_of(RealmRef other) const {
    if (other.scheme != scheme) return false;
    if (other.port != port) return false;
    if (!other.host.has_value() || !host.has_value()) return false;
    const auto& self_host = *host;
    const auto& other_host = *other.host;
    if (self_host.size() <= other_host.size()) return false;
    auto suffix = self_host.substr(self_host.size() - other_host.size());
    if (suffix != other_host) return false;
    return self_host[self_host.size() - other_host.size() - 1] == '.';
}

std::string RealmRef::to_string() const {
    std::string out(scheme);
    out += "://";
    if (host.has_value()) out += *host;
    if (port.has_value()) {
        out += ":";
        out += std::to_string(*port);
    }
    return out;
}

bool RealmRef::operator==(const Realm& other) const {
    return *this == RealmRef::from_realm(other);
}

// ============================================================
// Service
// ============================================================

std::optional<std::string> Service::host() const {
    try {
        auto u = DisplaySafeUrl::parse_relaxed(_url);
        if (u.has_host()) return u.host();
    } catch (...) {}
    return std::nullopt;
}

std::string_view Service::path() const {
    auto scheme_end = _url.find("://");
    if (scheme_end == std::string::npos) return "/";
    auto rest = std::string_view(_url).substr(scheme_end + 3);
    auto slash = rest.find('/');
    return slash == std::string_view::npos ? std::string_view("/") : rest.substr(slash);
}

std::variant<Service, ServiceParseError> Service::try_from_safe_url(const DisplaySafeUrl& url) {
    std::string scheme = url.scheme();
    if (scheme == "https") {
        return Service(url.to_raw_string());
    }
    if (scheme == "http") {
        std::string host = url.host();
        if (host == "localhost" || host == "127.0.0.1" || host == "[::1]") {
            return Service(url.to_raw_string());
        }
        return ServiceParseError(ServiceParseError::Kind::HttpsRequired,
                                 "HTTPS is required for non-local hosts");
    }
    return ServiceParseError(ServiceParseError::Kind::UnsupportedScheme,
                             "Unsupported scheme: " + scheme, scheme);
}

Service Service::from_url(std::string_view url) {
    DisplaySafeUrl parsed;
    try {
        parsed = DisplaySafeUrl::parse(url);
    } catch (const DisplaySafeUrlError& e) {
        if (e.kind() == DisplaySafeUrlErrorKind::RelativeUrlWithoutBase) {
            std::string with_https = "https://" + std::string(url);
            parsed = DisplaySafeUrl::parse(with_https);
        } else {
            throw ServiceParseError(ServiceParseError::Kind::InvalidUrl, e.what());
        }
    }
    auto res = try_from_safe_url(parsed);
    if (std::holds_alternative<ServiceParseError>(res)) {
        throw std::get<ServiceParseError>(std::move(res));
    }
    return std::get<Service>(std::move(res));
}

std::optional<Service> Service::try_from(std::string_view url) {
    try {
        return from_url(url);
    } catch (...) {
        return std::nullopt;
    }
}

// ============================================================
// Netrc (legacy wrapper using yv::netrc)
// ============================================================

Netrc::Netrc() {
    try {
        _inner = yv::netrc::Netrc::from_env();
        _has_inner = true;
    } catch (...) {
        _has_inner = false;
    }
}

Netrc::Netrc(const fs::path& path) {
    try {
        _inner = yv::netrc::Netrc::from_file(path);
        _has_inner = true;
    } catch (...) {
        _has_inner = false;
    }
}

std::optional<Netrc::Entry> Netrc::find(std::string_view host) const {
    if (_has_inner) {
        if (auto* auth = _inner.find_or_default(std::string(host))) {
            return Entry{std::string(host), auth->login, auth->password, auth->account};
        }
    }
    for (const auto& e : _entries) {
        if (e.machine == host) return e;
    }
    for (const auto& e : _entries) {
        if (e.machine == "*" || e.machine == "default") return e;
    }
    return std::nullopt;
}

// ============================================================
// TextCredentialStore (TOML credentials.toml with 0600 permissions)
// ============================================================

fs::path TextCredentialStore::directory_path() {
    if (const char* dir = std::getenv("UV_CREDENTIALS_DIR"); dir && dir[0] != '\0') {
        return fs::path(dir);
    }
    const char* home = std::getenv("HOME");
    if (!home || home[0] == '\0') home = std::getenv("USERPROFILE");
    if (!home || home[0] == '\0') return fs::path(".");
    if (const char* xdg = std::getenv("XDG_STATE_HOME"); xdg && xdg[0] != '\0') {
        return fs::path(xdg) / "uv" / "credentials";
    }
    return fs::path(home) / ".local" / "state" / "uv" / "credentials";
}

fs::path TextCredentialStore::default_file() {
    return directory_path() / "credentials.toml";
}

static bool is_valid_utf8(const std::string& s) {
    return is_valid_utf8_str(s);
}

TextCredentialStore TextCredentialStore::from_file(const fs::path& path) {
    TextCredentialStore store;
    std::ifstream f(path, std::ios::binary);
    if (!f) return store;

    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (content.empty()) return store;

    ::toml::value root;
    try {
        root = ::toml::parse_str(content);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Failed to parse TOML credential file: ") + e.what());
    }

    if (!root.is_table()) return store;
    const auto& tbl = root.as_table();
    auto it = tbl.find("credential");
    if (it == tbl.end()) return store;
    if (!it->second.is_array()) return store;

    for (const auto& item : it->second.as_array()) {
        if (!item.is_table()) continue;
        const auto& c = item.as_table();
        auto get_str = [&](const char* key) -> std::optional<std::string> {
            auto k = c.find(key);
            if (k == c.end()) return std::nullopt;
            if (k->second.is_string()) return k->second.as_string();
            return std::nullopt;
        };

        auto svc_str = get_str("service");
        if (!svc_str.has_value() || svc_str->empty()) continue;

        Service svc = Service::from_url(*svc_str);
        std::string scheme = get_str("scheme").value_or("basic");
        auto username = get_str("username");
        auto password = get_str("password");
        auto token = get_str("token");

        if (scheme == "bearer") {
            if (username.has_value()) {
                throw std::runtime_error("`username` cannot be provided with `scheme = bearer`");
            }
            if (password.has_value()) {
                throw std::runtime_error("`password` cannot be provided with `scheme = bearer`");
            }
            if (!token.has_value()) {
                throw std::runtime_error("`token` is required with `scheme = bearer`");
            }
            store._entries.push_back({svc, Credentials::bearer(*token)});
        } else {
            if (!username.has_value() || username->empty()) {
                throw std::runtime_error("`username` is required with `scheme = basic`");
            }
            if (token.has_value()) {
                throw std::runtime_error("`token` cannot be provided with `scheme = basic`");
            }
            store._entries.push_back({svc, Credentials::basic(*username, password)});
        }
    }

    return store;
}

std::optional<Credentials> TextCredentialStore::get_credentials(
    std::string_view url,
    std::optional<std::string_view> username) const {
    DisplaySafeUrl parsed;
    try {
        parsed = DisplaySafeUrl::parse_relaxed(url);
    } catch (...) {
        return std::nullopt;
    }
    return get_credentials(parsed, username);
}

std::optional<Credentials> TextCredentialStore::get_credentials(
    const DisplaySafeUrl& url,
    std::optional<std::string_view> username) const {
    Realm req_realm = Realm::from_url(url);
    std::string req_path = url.path();
    std::string req_norm(url.as_str());

    // 1. Exact lookup first (service + username), checking for ambiguity
    const Credentials* exact_match = nullptr;
    for (const auto& e : _entries) {
        if (e.service.url() == req_norm) {
            if (!username.has_value() || e.credentials.username() == *username) {
                if (exact_match != nullptr) {
                    throw LookupError(url.to_redacted_string());
                }
                exact_match = &e.credentials;
            }
        }
    }
    if (exact_match != nullptr) {
        return *exact_match;
    }

    // 2. Prefix match within the same realm
    std::optional<std::size_t> best_spec;
    const Credentials* best_cred = nullptr;

    for (const auto& e : _entries) {
        DisplaySafeUrl svc_url = DisplaySafeUrl::parse_relaxed(e.service.url());
        Realm svc_realm = Realm::from_url(svc_url);
        if (!(svc_realm == req_realm)) continue;

        if (!is_path_prefix(svc_url.path(), req_path)) continue;

        if (username.has_value()) {
            auto eu = e.credentials.username();
            if (!eu.has_value() || *eu != *username) continue;
        }

        std::size_t spec = svc_url.path().size();
        if (!best_spec.has_value() || spec > *best_spec) {
            best_spec = spec;
            best_cred = &e.credentials;
        } else if (spec == *best_spec) {
            throw LookupError(url.to_redacted_string());
        }
    }

    if (best_cred) return *best_cred;
    return std::nullopt;
}

void TextCredentialStore::insert(const Service& service, Credentials creds) {
    Username uname = (creds.kind() == Credentials::Kind::Basic)
        ? creds.username_obj()
        : Username::none();
    for (auto& e : _entries) {
        Username eu = (e.credentials.kind() == Credentials::Kind::Basic)
            ? e.credentials.username_obj()
            : Username::none();
        if (e.service == service && eu == uname) {
            e.credentials = std::move(creds);
            return;
        }
    }
    _entries.push_back({service, std::move(creds)});
}

void TextCredentialStore::remove(const Service& service, const Username& username) {
    std::erase_if(_entries, [&](const Entry& e) {
        Username eu = (e.credentials.kind() == Credentials::Kind::Basic)
            ? e.credentials.username_obj()
            : Username::none();
        return e.service == service && eu == username;
    });
}

bool TextCredentialStore::remove_for_url(std::string_view url,
                                         std::optional<std::string_view> username) {
    DisplaySafeUrl req;
    try {
        req = DisplaySafeUrl::parse_relaxed(url);
    } catch (...) {
        return false;
    }
    Realm req_realm = Realm::from_url(req);
    std::size_t before = _entries.size();
    std::erase_if(_entries, [&](const Entry& e) {
        try {
            DisplaySafeUrl svc_url = DisplaySafeUrl::parse_relaxed(e.service.url());
            if (!(Realm::from_url(svc_url) == req_realm)) return false;
            if (!is_path_prefix(svc_url.path(), req.path())) return false;
            if (username.has_value()) {
                auto eu = e.credentials.username();
                if (!eu.has_value() || *eu != *username) return false;
            }
            return true;
        } catch (...) {
            return false;
        }
    });
    return _entries.size() < before;
}

std::vector<std::pair<Service, Credentials>> TextCredentialStore::list() const {
    std::vector<std::pair<Service, Credentials>> out;
    out.reserve(_entries.size());
    for (const auto& e : _entries) {
        out.emplace_back(e.service, e.credentials);
    }
    return out;
}

std::string TextCredentialStore::to_toml_string() const {
    auto escape_toml_str = [](std::string_view s) -> std::string {
        std::string out;
        out.reserve(s.size() + 2);
        out.push_back('"');
        for (char c : s) {
            switch (c) {
                case '\\': out += "\\\\"; break;
                case '"': out += "\\\""; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (static_cast<unsigned char>(c) < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
                        out += buf;
                    } else {
                        out.push_back(c);
                    }
                    break;
            }
        }
        out.push_back('"');
        return out;
    };

    std::ostringstream out;
    for (const auto& e : _entries) {
        out << "[[credential]]\n";
        out << "service = " << escape_toml_str(e.service.to_string()) << "\n";
        if (e.credentials.kind() == Credentials::Kind::Bearer) {
            out << "scheme = \"bearer\"\n";
            out << "token = " << escape_toml_str(e.credentials.token().as_string()) << "\n";
        } else {
            out << "scheme = \"basic\"\n";
            if (auto u = e.credentials.username()) {
                out << "username = " << escape_toml_str(*u) << "\n";
            }
            if (auto p = e.credentials.password_str()) {
                out << "password = " << escape_toml_str(*p) << "\n";
            }
        }
        out << "\n";
    }
    return out.str();
}

void TextCredentialStore::write(const fs::path& path) const {
    std::error_code ec;
    if (path.has_parent_path()) {
        fs::create_directories(path.parent_path(), ec);
#ifdef __unix__
        // Tighten managed credentials directory to 0700 if it is the default dir.
        if (path.parent_path() == directory_path()) {
            ::chmod(path.parent_path().c_str(), 0700);
        }
#endif
    }

    std::string content = to_toml_string();

    // Atomic write via temp file + rename with 0600 permissions on Unix.
    auto tmp = path;
    tmp += ".tmp";
#ifdef __unix__
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        throw std::runtime_error("Failed to open credentials file for writing: " + tmp.string());
    }
    ::fchmod(fd, 0600);
    const char* p = content.data();
    std::size_t rem = content.size();
    while (rem > 0) {
        ssize_t w = ::write(fd, p, rem);
        if (w <= 0) {
            ::close(fd);
            fs::remove(tmp, ec);
            throw std::runtime_error("Failed to write credentials file: " + tmp.string());
        }
        p += w;
        rem -= static_cast<std::size_t>(w);
    }
    ::close(fd);
#else
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) throw std::runtime_error("Failed to open credentials file for writing: " + tmp.string());
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
#endif
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
        throw std::runtime_error("Failed to rename credentials file: " + ec.message());
    }
}

// ============================================================
// KeyringProvider factory
// ============================================================

namespace {

class DisabledKeyringProvider : public KeyringProvider {
public:
    std::optional<Credentials> get_credentials(std::string_view) override { return std::nullopt; }
    bool set_credentials(std::string_view, const Credentials&) override { return false; }
    bool delete_credentials(std::string_view) override { return false; }
};

class SubprocessKeyringProvider : public KeyringProvider {
public:
    explicit SubprocessKeyringProvider(yv::keyring::KeyringProvider inner)
        : _inner(std::move(inner)) {}

    std::optional<Credentials> get_credentials(std::string_view service_name) override {
        auto res = _inner.fetch_service(service_name, std::nullopt);
        if (!res) return std::nullopt;
        return Credentials::basic(res->username, res->password);
    }

    std::optional<Credentials> get_credentials(std::string_view service_name,
                                               std::optional<std::string_view> username) override {
        auto res = _inner.fetch_service(service_name, username);
        if (!res) return std::nullopt;
        return Credentials::basic(res->username, res->password);
    }

    bool set_credentials(std::string_view, const Credentials&) override {
        // Subprocess keyring provider does not support storing credentials.
        return false;
    }

    bool delete_credentials(std::string_view) override { return false; }

    std::optional<bool> store_url(const DisplaySafeUrl& url, const Credentials& creds) override {
        auto u = creds.username();
        auto p = creds.password_str();
        if (!u.has_value() || !p.has_value()) return false;
        return _inner.store(url, std::string(*u), std::string(*p));
    }

    bool remove_url(const DisplaySafeUrl& url, std::string_view username) override {
        return _inner.remove(url, username);
    }

private:
    yv::keyring::KeyringProvider _inner;
};

} // namespace

std::unique_ptr<KeyringProvider> create_keyring_provider(KeyringProviderType type) {
    if (type == KeyringProviderType::Disabled) {
        return std::make_unique<DisabledKeyringProvider>();
    }
    return std::make_unique<SubprocessKeyringProvider>(yv::keyring::KeyringProvider::subprocess());
}

// ============================================================
// Index & Indexes
// ============================================================

bool Index::is_prefix_for(const DisplaySafeUrl& req_url) const {
    DisplaySafeUrl root = DisplaySafeUrl::parse_relaxed(root_url);
    if (root.scheme() != req_url.scheme()) return false;
    if (root.host() != req_url.host()) return false;
    if (root.port_or_known_default() != req_url.port_or_known_default()) return false;
    return is_path_prefix(root.path(), req_url.path());
}

void Indexes::insert(std::string url, AuthPolicy policy) {
    _policies[url] = policy;
    Index idx;
    idx.url = url;
    idx.root_url = url;
    idx.auth_policy = policy;
    _indexes.push_back(std::move(idx));
}

void Indexes::insert(Index index) {
    _policies[index.url] = index.auth_policy;
    _indexes.push_back(std::move(index));
}

AuthPolicy Indexes::get(std::string_view url) const {
    auto it = _policies.find(url);
    if (it != _policies.end()) return it->second;
    std::string normalized(url);
    while (!normalized.empty()) {
        auto slash = normalized.rfind('/');
        if (slash == std::string::npos) break;
        normalized.resize(slash);
        auto it2 = _policies.find(normalized);
        if (it2 != _policies.end()) return it2->second;
    }
    return AuthPolicy::Auto;
}

const Index* Indexes::index_for(const DisplaySafeUrl& url) const {
    const Index* best = nullptr;
    std::size_t best_len = 0;
    for (const auto& idx : _indexes) {
        if (!idx.is_prefix_for(url)) continue;
        std::size_t len = idx.root_url.size();
        if (!best || len > best_len) {
            best = &idx;
            best_len = len;
        }
    }
    return best;
}

// ============================================================
// CredentialsCache (in-memory cache + UrlTrie)
// ============================================================

bool CredentialsCache::store_credentials_from_url(const DisplaySafeUrl& url) {
    auto creds = Credentials::from_url(url);
    if (!creds) return false;
    store_credentials(url, std::move(*creds));
    return true;
}

bool CredentialsCache::store_credentials_from_url(std::string_view url) {
    try {
        return store_credentials_from_url(DisplaySafeUrl::parse_relaxed(url));
    } catch (...) {
        return false;
    }
}

void CredentialsCache::store_credentials(const DisplaySafeUrl& url, Credentials creds) {
    if (creds.is_empty()) return;
    insert(url, std::make_shared<Authentication>(std::move(creds)));
}

void CredentialsCache::store_credentials(std::string_view url, Credentials creds) {
    try {
        store_credentials(DisplaySafeUrl::parse_relaxed(url), std::move(creds));
    } catch (...) {}
}

std::optional<std::shared_ptr<const Authentication>> CredentialsCache::get_realm(
    const Realm& realm,
    const Username& username) const {
    auto key = std::make_pair(realm, username);
    auto it = _realms.find(key);
    if (it == _realms.end()) return std::nullopt;

    auto auth = it->second;
    if (username.is_some() && !auth->password().has_value()) {
        return std::nullopt;
    }
    return auth;
}

std::optional<std::shared_ptr<const Authentication>> CredentialsCache::get_url(
    const DisplaySafeUrl& url,
    const Username& username) const {
    auto segs = url.path_segments();
    if (!segs.has_value()) return std::nullopt;

    const TrieNode* node = &_url_trie;
    std::optional<std::shared_ptr<const Authentication>> best;

    auto step = [&](std::string_view comp) -> bool {
        auto it = node->children.find(comp);
        if (it == node->children.end()) return false;
        node = it->second.get();
        if (node->value.has_value()) {
            best = *node->value;
        }
        return true;
    };

    std::string realm_str = Realm::from_url(url).to_string();
    if (!step(realm_str)) return std::nullopt;
    for (const auto& seg : *segs) {
        if (seg.empty()) continue;
        if (!step(seg)) break;
    }

    if (best.has_value()) {
        const auto& auth = *best;
        if (username.is_none() || username.as_deref() == auth->username()) {
            if (username.is_some() && !auth->password().has_value()) {
                return std::nullopt;
            }
            return auth;
        }
    }
    return std::nullopt;
}

std::optional<std::shared_ptr<const Authentication>> CredentialsCache::get_url(
    std::string_view url,
    const Username& username) const {
    try {
        return get_url(DisplaySafeUrl::parse_relaxed(url), username);
    } catch (...) {
        return std::nullopt;
    }
}

void CredentialsCache::insert(const DisplaySafeUrl& url,
                              std::shared_ptr<const Authentication> auth) {
    if (!auth || auth->is_empty()) return;

    Realm realm = Realm::from_url(url);
    Username uname = auth->to_username();

    auto insert_realm_key = [&](const std::pair<Realm, Username>& key) {
        auto it = _realms.find(key);
        if (auth->is_authenticated()) {
            _realms[key] = auth;
        } else {
            if (it == _realms.end() || !it->second->password().has_value()) {
                _realms[key] = auth;
            }
        }
    };

    if (uname.is_some()) {
        insert_realm_key({realm, uname});
    }
    insert_realm_key({realm, Username::none()});

    // Insert into URL trie (hierarchical URLs only)
    auto segs = url.path_segments();
    if (!segs.has_value()) return;

    TrieNode* node = &_url_trie;
    auto advance = [&](const std::string& comp) {
        auto it = node->children.find(comp);
        if (it == node->children.end()) {
            auto child = std::make_unique<TrieNode>();
            auto* raw = child.get();
            node->children.emplace(comp, std::move(child));
            node = raw;
        } else {
            node = it->second.get();
        }
    };

    advance(realm.to_string());
    for (const auto& seg : *segs) {
        if (seg.empty()) continue;
        advance(seg);
    }
    node->value = auth;
}

void CredentialsCache::insert(std::string_view url,
                              std::shared_ptr<const Authentication> auth) {
    try {
        insert(DisplaySafeUrl::parse_relaxed(url), std::move(auth));
    } catch (...) {}
}

// ============================================================
// OIDC token decoder (uv-auth/src/oidc.rs)
// ============================================================

std::string decode_oidc_token_json(std::string_view token) {
    auto dot1 = token.find('.');
    if (dot1 == std::string_view::npos) {
        throw OidcTokenError(OidcTokenError::Kind::Format,
                             "Invalid OIDC token: expected three JWT segments");
    }
    auto dot2 = token.find('.', dot1 + 1);
    if (dot2 == std::string_view::npos || token.find('.', dot2 + 1) != std::string_view::npos) {
        throw OidcTokenError(OidcTokenError::Kind::Format,
                             "Invalid OIDC token: expected three JWT segments");
    }

    std::string_view payload_b64 = token.substr(dot1 + 1, dot2 - dot1 - 1);
    auto decoded = base64url_decode_no_pad(payload_b64);
    if (!decoded) {
        throw OidcTokenError(OidcTokenError::Kind::Encoding,
                             "Invalid base64url payload in OIDC token");
    }

    try {
        auto j = nlohmann::json::parse(*decoded);
        return j.dump();
    } catch (const nlohmann::json::exception& e) {
        throw OidcTokenError(OidcTokenError::Kind::Claims,
                             std::string("Invalid OIDC claims: ") + e.what());
    }
}

// ============================================================
// CredentialsPrompt
// ============================================================

std::optional<Credentials> CredentialsPrompt::prompt() {
    std::lock_guard<std::mutex> lk(_mutex);
    if (_attempted) return _credentials;
    _attempted = true;
    _credentials = _callback();
    return _credentials;
}

std::optional<Credentials> CredentialsPrompt::credentials() const {
    std::lock_guard<std::mutex> lk(_mutex);
    return _credentials;
}

// ============================================================
// AuthMiddleware (multi-layer credential resolution & 401/403 retry)
// ============================================================

AuthMiddleware::AuthMiddleware(Config config) : _config(std::move(config)) {
    if (_config.netrc_path.has_value()) {
        try {
            _raw_netrc = yv::netrc::Netrc::from_file(*_config.netrc_path);
            _netrc.emplace(*_config.netrc_path);
        } catch (...) {
            _raw_netrc.reset();
            _netrc.reset();
        }
    } else {
        // Try NETRC env or ~/.netrc / _netrc
        if (const char* env_path = std::getenv("NETRC"); env_path && env_path[0] != '\0') {
            try {
                _raw_netrc = yv::netrc::Netrc::from_file(env_path);
                _netrc.emplace(fs::path(env_path));
            } catch (...) {}
        } else {
            _netrc.emplace();
            if (_netrc->raw() != nullptr) {
                _raw_netrc = *_netrc->raw();
            }
        }
    }

    if (_config.use_text_store) {
        auto path = _config.text_store_path.value_or(TextCredentialStore::default_file());
        if (fs::exists(path)) {
            try {
                _text_store = TextCredentialStore::from_file(path);
            } catch (...) {
                _text_store.reset();
            }
        } else {
            _text_store.emplace();
        }
    }

    _keyring = create_keyring_provider(_config.keyring);

    for (const auto& idx : _config.indexes) {
        _indexes.insert(idx);
    }
}

std::optional<Credentials> AuthMiddleware::fetch_external_credentials(
    const DisplaySafeUrl& url,
    std::optional<std::string_view> username,
    const Index* index,
    AuthPolicy policy,
    CredentialSource* out_source) {
    // 1. Environment variables UV_INDEX_<NAME>_USERNAME / PASSWORD
    if (_config.env_index_name.has_value()) {
        if (auto creds = Credentials::from_env(*_config.env_index_name)) {
            if (!username.has_value() || creds->username() == username) {
                if (out_source) *out_source = CredentialSource::Environment;
                return creds;
            }
        }
    }

    // 2. TextCredentialStore (credentials.toml)
    if (_text_store.has_value()) {
        try {
            if (auto creds = _text_store->get_credentials(url, username)) {
                if (out_source) *out_source = CredentialSource::TextStore;
                return creds;
            }
        } catch (const LookupError&) {
            // Ambiguous username; fall through
        }
    }

    // 3. .netrc
    if (_raw_netrc.has_value()) {
        if (auto creds = Credentials::from_netrc(*_raw_netrc, url, username)) {
            if (out_source) *out_source = CredentialSource::Netrc;
            return creds;
        }
    }

    // 4. KeyringProvider
    if (_keyring) {
        if (username.has_value() || policy == AuthPolicy::Always) {
            if (auto creds = _keyring->get_credentials(url.as_str(), username)) {
                if (out_source) *out_source = CredentialSource::Keyring;
                return creds;
            }
            auto host = url.has_host() ? url.host() : std::string();
            if (url.port().has_value()) host += ":" + std::to_string(*url.port());
            if (!host.empty()) {
                if (auto creds = _keyring->get_credentials(host, username)) {
                    if (out_source) *out_source = CredentialSource::Keyring;
                    return creds;
                }
            }
        }
    }

    // 5. UV_PUBLISH_TOKEN fallback
    if (_config.publish_token.has_value() && !_config.publish_token->empty()) {
        if (out_source) *out_source = CredentialSource::Environment;
        return Credentials::basic("__token__", _config.publish_token);
    }

    return std::nullopt;
}

std::optional<Credentials> AuthMiddleware::lookup_credentials(
    const DisplaySafeUrl& url,
    std::optional<std::string_view> username,
    CredentialSource* out_source) {
    const Index* index = _indexes.index_for(url);
    AuthPolicy policy = index ? index->auth_policy : _config.default_policy;
    if (policy == AuthPolicy::Never) return std::nullopt;

    Username uname_obj = Username(
        username ? std::optional<std::string>(std::string(*username)) : std::nullopt);

    // 1. Explicit URL credentials (highest priority)
    try {
        if (auto creds = Credentials::from_url(url)) {
            if (!username.has_value() || creds->username() == username) {
                _cache.store_credentials(url, *creds);
                if (out_source) *out_source = CredentialSource::Url;
                return creds;
            }
        }
    } catch (const CredentialsFromUrlError&) {
        // Invalid UTF-8 in URL credentials
    }

    // 2. In-memory cache: index URL -> URL trie -> realm
    if (index) {
        if (auto cached = _cache.get_url(index->url, uname_obj)) {
            if (out_source) *out_source = CredentialSource::InMemoryCache;
            return (*cached)->credentials();
        }
    }
    if (auto cached = _cache.get_url(url, uname_obj)) {
        if (out_source) *out_source = CredentialSource::InMemoryCache;
        return (*cached)->credentials();
    }
    if (auto cached = _cache.get_realm(Realm::from_url(url), uname_obj)) {
        if (out_source) *out_source = CredentialSource::InMemoryCache;
        return (*cached)->credentials();
    }

    // 3. External providers: env -> TextStore -> .netrc -> Keyring -> publish_token
    auto ext = fetch_external_credentials(url, username, index, policy, out_source);
    if (ext.has_value()) {
        if (!ext->is_empty()) {
            _cache.store_credentials(url, *ext);
        }
        return ext;
    }

    return std::nullopt;
}

std::optional<std::string> AuthMiddleware::authenticate(
    std::string_view url,
    std::optional<std::string_view> username) {
    DisplaySafeUrl parsed;
    try {
        parsed = DisplaySafeUrl::parse_relaxed(url);
    } catch (...) {
        return std::nullopt;
    }
    auto creds = lookup_credentials(parsed, username);
    if (!creds.has_value()) return std::nullopt;
    return creds->to_header_value();
}

AuthRequestOutcome AuthMiddleware::prepare_request(const AuthRequest& req) {
    AuthRequestOutcome outcome;
    outcome.request = req;

    DisplaySafeUrl parsed;
    try {
        parsed = DisplaySafeUrl::parse_relaxed(req.url);
    } catch (...) {
        return outcome;
    }

    const Index* index = _indexes.index_for(parsed);
    AuthPolicy policy = index ? index->auth_policy : _config.default_policy;

    // Check explicit credentials embedded in the request headers or URL.
    std::optional<Credentials> request_creds;
    try {
        request_creds = Credentials::from_url(parsed);
    } catch (...) {}
    if (!request_creds.has_value()) {
        if (auto auth_hdr = find_header(req.headers, "Authorization")) {
            request_creds = Credentials::from_header_value(*auth_hdr);
        }
    }

    if (policy == AuthPolicy::Never) {
        return outcome;
    }

    if (request_creds.has_value()) {
        if (request_creds->is_authenticated()) {
            request_creds->apply_to_headers(outcome.request.headers);
            outcome.authenticated = true;
            outcome.source = CredentialSource::Url;
            _cache.store_credentials(parsed, *request_creds);
            return outcome;
        }
        // Incomplete (username-only) request creds: look up password by username.
        if (auto creds = lookup_credentials(parsed, request_creds->username(), &outcome.source)) {
            creds->apply_to_headers(outcome.request.headers);
            outcome.authenticated = creds->is_authenticated();
            return outcome;
        }
        request_creds->apply_to_headers(outcome.request.headers);
        return outcome;
    }

    // No request credentials: check URL-level cache first so we don't rely on a failed request.
    if (auto cached = _cache.get_url(parsed, Username::none())) {
        if ((*cached)->is_authenticated()) {
            (*cached)->apply_to_headers(outcome.request.headers);
            outcome.authenticated = true;
            outcome.source = CredentialSource::InMemoryCache;
            return outcome;
        }
    }

    // Under Always or only_authenticated, eagerly fetch credentials before sending.
    if (policy == AuthPolicy::Always || _config.only_authenticated) {
        if (auto creds = lookup_credentials(parsed, std::nullopt, &outcome.source)) {
            creds->apply_to_headers(outcome.request.headers);
            outcome.authenticated = creds->is_authenticated();
            return outcome;
        }
        if (_config.credentials_prompt) {
            if (auto prompted = _config.credentials_prompt->prompt()) {
                prompted->apply_to_headers(outcome.request.headers);
                outcome.authenticated = prompted->is_authenticated();
                _cache.store_credentials(parsed, *prompted);
                return outcome;
            }
        }
    }

    return outcome;
}

std::optional<AuthRequest> AuthMiddleware::handle_auth_failure(
    const AuthRequest& original_request,
    int status_code) {
    if (status_code != 401 && status_code != 403 && status_code != 404) {
        return std::nullopt;
    }

    DisplaySafeUrl parsed;
    try {
        parsed = DisplaySafeUrl::parse_relaxed(original_request.url);
    } catch (...) {
        return std::nullopt;
    }

    const Index* index = _indexes.index_for(parsed);
    AuthPolicy policy = index ? index->auth_policy : _config.default_policy;
    if (policy == AuthPolicy::Never) return std::nullopt;

    CredentialSource source = CredentialSource::InMemoryCache;
    auto creds = lookup_credentials(parsed, std::nullopt, &source);
    if (!creds.has_value() || creds->is_empty()) {
        return std::nullopt;
    }

    AuthRequest retry = original_request;
    creds->apply_to_headers(retry.headers);
    return retry;
}

void AuthMiddleware::set_credentials(std::string_view url, Credentials creds) {
    _cache.store_credentials(url, std::move(creds));
}

void AuthMiddleware::set_credentials(const DisplaySafeUrl& url, Credentials creds) {
    _cache.store_credentials(url, std::move(creds));
}

void AuthMiddleware::reload_netrc() {
    _raw_netrc.reset();
    _netrc.reset();
    if (_config.netrc_path.has_value()) {
        try {
            _raw_netrc = yv::netrc::Netrc::from_file(*_config.netrc_path);
            _netrc.emplace(*_config.netrc_path);
        } catch (...) {}
    } else {
        _netrc.emplace();
        if (_netrc->raw() != nullptr) {
            _raw_netrc = *_netrc->raw();
        }
    }
}

void AuthMiddleware::reload_text_store() {
    _text_store.reset();
    if (_config.use_text_store) {
        auto path = _config.text_store_path.value_or(TextCredentialStore::default_file());
        if (fs::exists(path)) {
            try {
                _text_store = TextCredentialStore::from_file(path);
            } catch (...) {}
        } else {
            _text_store.emplace();
        }
    }
}

} // namespace yv::auth
