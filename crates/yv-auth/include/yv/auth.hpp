#pragma once

#include "yv/static.hpp"

#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <unordered_map>
#include <optional>
#include <variant>
#include <memory>
#include <functional>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace fs = std::filesystem;

namespace yv::auth {

// ============================================================
// Credentials types
// ============================================================

/// Masked password type
class Password {
public:
    Password() = default;
    explicit Password(std::string s) : _value(std::move(s)) {}
    const std::string& str() const { return _value; }
    bool empty() const { return _value.empty(); }
    explicit operator bool() const { return !empty(); }
    bool operator==(const Password&) const = default;
private:
    std::string _value;
};

/// Masked token type
class Token {
public:
    Token() = default;
    explicit Token(std::vector<uint8_t> data) : _data(std::move(data)) {}
    explicit Token(std::string s) : _data(s.begin(), s.end()) {}
    const std::vector<uint8_t>& data() const { return _data; }
    bool empty() const { return _data.empty(); }
    std::string as_string() const { return std::string(_data.begin(), _data.end()); }
    bool operator==(const Token&) const = default;
private:
    std::vector<uint8_t> _data;
};

/// Username with empty-is-None semantics
class Username {
public:
    Username() = default;
    explicit Username(std::optional<std::string> s) : _value(std::move(s)) {
        if (_value && _value->empty()) _value.reset();
    }
    static Username none() { return Username(); }
    bool is_none() const { return !_value.has_value(); }
    bool is_some() const { return _value.has_value(); }
    std::optional<std::string_view> as_deref() const {
        return _value ? std::optional<std::string_view>(*_value) : std::nullopt;
    }
    const std::optional<std::string>& value() const { return _value; }
    bool operator==(const Username&) const = default;
    bool operator<(const Username& o) const { return _value < o._value; }
private:
    std::optional<std::string> _value;
};

/// Full credentials: either Basic (user+pass) or Bearer (token)
class Credentials {
public:
    enum class Kind { Basic, Bearer };

    static Credentials basic(std::optional<std::string> user, std::optional<std::string> pass) {
        Credentials c;
        c._kind = Kind::Basic;
        c._username = Username(std::move(user));
        c._password = pass ? Password(std::move(*pass)) : Password();
        return c;
    }

    static Credentials bearer(std::string token) {
        Credentials c;
        c._kind = Kind::Bearer;
        c._token = Token(std::move(token));
        return c;
    }

    Kind kind() const { return _kind; }
    const Username& username() const { return _username; }
    const Password& password() const { return _password; }
    const Token& token() const { return _token; }

    bool is_authenticated() const {
        if (_kind == Kind::Basic) return !_password.empty();
        return !_token.empty();
    }
    bool is_empty() const {
        if (_kind == Kind::Basic) return _username.is_none() && _password.empty();
        return _token.empty();
    }

    /// Extract credentials from a URL (user:pass@host)
    static std::optional<Credentials> from_url(std::string_view url);

    /// Extract credentials from a netrc file for a URL
    static std::optional<Credentials> from_netrc(std::string_view url, const class Netrc& netrc);

    bool operator==(const Credentials&) const = default;
private:
    Credentials() = default;
    Kind _kind = Kind::Basic;
    Username _username;
    Password _password;
    Token _token;
};

// ============================================================
// Authentication wrapper (Arc<Authentication> in Rust)
// ============================================================

class Authentication {
public:
    explicit Authentication(Credentials creds) : _credentials(std::move(creds)) {}

    const Credentials& credentials() const { return _credentials; }
    std::optional<std::string_view> username() const { return _credentials.username().as_deref(); }
    std::optional<std::string_view> password() const {
        auto& p = _credentials.password();
        return p.empty() ? std::nullopt : std::optional<std::string_view>(p.str());
    }
    const Token& token() const { return _credentials.token(); }
    bool is_authenticated() const { return _credentials.is_authenticated(); }
    bool is_empty() const { return _credentials.is_empty(); }
    Username to_username() const { return _credentials.username(); }
    std::string to_basic_header() const;
    std::string to_bearer_header() const;

private:
    Credentials _credentials;
};

// ============================================================
// Realm (scheme + host + port for auth scope matching)
// ============================================================

class Realm {
public:
    Realm() = default;
    Realm(std::string scheme, std::optional<std::string> host, std::optional<uint16_t> port)
        : _scheme(std::move(scheme)), _host(std::move(host)), _port(port) {}

    static Realm from_url(std::string_view url);

    const std::string& scheme() const { return _scheme; }
    const std::optional<std::string>& host() const { return _host; }
    std::optional<uint16_t> port() const { return _port; }

    std::string to_string() const;

    bool is_subdomain_of(const Realm& other) const;

    bool operator==(const Realm&) const = default;
    bool operator<(const Realm& o) const {
        if (_scheme != o._scheme) return _scheme < o._scheme;
        if (_host != o._host) return _host < o._host;
        if (_port != o._port) return _port < o._port;
        return false;
    }

private:
    std::string _scheme;
    std::optional<std::string> _host;
    std::optional<uint16_t> _port;
};

// ============================================================
// Service (normalized URL for credential lookup)
// ============================================================

class Service {
public:
    explicit Service(std::string url) : _url(std::move(url)) {}
    const std::string& url() const { return _url; }
    std::string_view path() const;
    std::string to_string() const;

    static Service from_url(std::string_view url);
    static std::optional<Service> try_from(std::string_view url);

    bool operator==(const Service&) const = default;
    bool operator<(const Service& o) const { return _url < o._url; }

private:
    std::string _url;
};

// ============================================================
// AuthScheme
// ============================================================

enum class AuthScheme {
    Basic,
    Bearer,
};

// ============================================================
// Netrc wrapper
// ============================================================

class Netrc {
public:
    struct Entry {
        std::string machine;
        std::string login;
        std::string password;
    };

    Netrc();
    explicit Netrc(const fs::path& path);
    std::optional<Entry> find(std::string_view host) const;

private:
    std::vector<Entry> _entries;
};

// ============================================================
// TextCredentialStore (TOML-based credentials file)
// ============================================================

class TextCredentialStore {
public:
    TextCredentialStore() = default;

    /// Path to the default credentials file
    static fs::path default_file();

    /// Read credentials from a file
    static TextCredentialStore from_file(const fs::path& path);

    /// Get credentials for a URL and optional username
    std::optional<Credentials> get_credentials(std::string_view url, std::optional<std::string_view> username = std::nullopt) const;

    /// Store credentials
    void insert(const Service& service, Credentials creds);

    /// Remove credentials
    void remove(const Service& service, const Username& username);

    /// Write credentials to a file
    void write(const fs::path& path) const;

    bool empty() const { return _entries.empty(); }

private:
    struct Entry {
        Service service;
        Credentials credentials;
    };
    std::vector<Entry> _entries;
};

// ============================================================
// KeyringProvider (system credential store)
// ============================================================

enum class KeyringProviderType {
    Disabled,
    Subprocess,
    Auto,
};

class KeyringProvider {
public:
    virtual ~KeyringProvider() = default;
    virtual std::optional<Credentials> get_credentials(std::string_view service_name) = 0;
    virtual bool set_credentials(std::string_view service_name, const Credentials& creds) = 0;
    virtual bool delete_credentials(std::string_view service_name) = 0;
};

std::unique_ptr<KeyringProvider> create_keyring_provider(KeyringProviderType type = KeyringProviderType::Auto);

// ============================================================
// CredentialSource - where credentials came from
// ============================================================

enum class CredentialSource {
    /// From URL directly (https://user:pass@host)
    Url,
    /// From netrc file
    Netrc,
    /// From TOML credentials file
    TextStore,
    /// From system keyring
    Keyring,
    /// From environment variables
    Environment,
    /// Bearer token from PyX (e.g., PyPI trusted publishing)
    Pyx,
};

// ============================================================
// AuthPolicy
// ============================================================

enum class AuthPolicy {
    AllowUnauthenticated,
    RequireAuthenticated,
};

// ============================================================
// Indexes (URL → AuthPolicy mapping)
// ============================================================

class Indexes {
public:
    void insert(std::string url, AuthPolicy policy) {
        _policies[std::move(url)] = policy;
    }
    AuthPolicy get(std::string_view url) const;
private:
    std::map<std::string, AuthPolicy, std::less<>> _policies;
};

// ============================================================
// CredentialsCache (in-memory auth cache)
// ============================================================

class CredentialsCache {
public:
    CredentialsCache() = default;

    /// Store credentials from URL
    bool store_credentials_from_url(std::string_view url);

    /// Store explicit credentials
    void store_credentials(std::string_view url, Credentials creds);

    /// Look up credentials by realm and username
    std::optional<std::shared_ptr<const Authentication>> get_realm(const Realm& realm, const Username& username) const;

    /// Look up credentials by full URL
    std::optional<std::shared_ptr<const Authentication>> get_url(std::string_view url, const Username& username) const;

    /// Insert credentials into cache
    void insert(std::string_view url, std::shared_ptr<const Authentication> auth);

private:
    std::map<std::pair<Realm, Username>, std::shared_ptr<const Authentication>> _realms;
    // Trie for URL-based lookups
    struct TrieNode {
        std::map<std::string, std::unique_ptr<TrieNode>, std::less<>> children;
        std::optional<std::shared_ptr<const Authentication>> value;
    };
    TrieNode _url_trie;
};

// ============================================================
// AccessToken (for PyX-based auth)
// ============================================================

struct AccessToken {
    std::string token;
    std::chrono::system_clock::time_point expires_at;
    bool is_expired() const { return std::chrono::system_clock::now() >= expires_at; }
};

// ============================================================
// PyxTokenStore (persistent token storage)
// ============================================================

class PyxTokenStore {
public:
    virtual ~PyxTokenStore() = default;
    virtual std::optional<AccessToken> get(std::string_view url) = 0;
    virtual void set(std::string_view url, const AccessToken& token) = 0;
    virtual void remove(std::string_view url) = 0;
};

constexpr int DEFAULT_PYX_TOLERANCE_SECS = 300;

// ============================================================
// AuthMiddleware (authentication middleware for HTTP clients)
// ============================================================

class AuthMiddleware {
public:
    struct Config {
        std::optional<fs::path> netrc_path;
        bool use_text_store = true;
        std::optional<fs::path> text_store_path;
        KeyringProviderType keyring = KeyringProviderType::Auto;
        AuthPolicy default_policy = AuthPolicy::AllowUnauthenticated;
        std::optional<std::string> publish_token; // UV_PUBLISH_TOKEN
    };

    explicit AuthMiddleware(Config config);

    /// Authenticate a URL: returns optional auth header value
    std::optional<std::string> authenticate(std::string_view url);

    /// Set credentials for a URL
    void set_credentials(std::string_view url, Credentials creds);

    /// Reload netrc
    void reload_netrc();

    /// Get the credentials cache
    CredentialsCache& cache() { return _cache; }
    const CredentialsCache& cache() const { return _cache; }

private:
    Config _config;
    CredentialsCache _cache;
    std::optional<Netrc> _netrc;
    std::optional<TextCredentialStore> _text_store;
    std::unique_ptr<KeyringProvider> _keyring;
    std::unique_ptr<PyxTokenStore> _pyx_store;
};

// ============================================================
// Authorization header encoding (RFC 7617)
// ============================================================

inline std::string basic_auth_header(std::string_view username, std::string_view password) {
    std::string combined(username);
    combined += ':';
    combined += password;
    // Simple base64 (we use a portable implementation below)
    static const char* kBase64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    result.reserve(((combined.size() + 2) / 3) * 4);
    for (size_t i = 0; i < combined.size(); i += 3) {
        uint32_t tri = 0;
        for (int j = 0; j < 3; ++j) {
            tri <<= 8;
            if (i + j < combined.size()) tri |= static_cast<uint8_t>(combined[i + j]);
        }
        for (int j = 3; j >= 0; --j) {
            if (i * 8 / 6 + (3 - j) < (combined.size() * 8 + 5) / 6)
                result.push_back(kBase64[(tri >> (j * 6)) & 0x3F]);
            else
                result.push_back('=');
        }
    }
    return "Basic " + result;
}

inline std::string bearer_auth_header(std::string_view token) {
    return "Bearer " + std::string(token);
}

} // namespace yv::auth
