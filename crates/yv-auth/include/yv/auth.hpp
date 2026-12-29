#pragma once

#include "yv/keyring.hpp"
#include "yv/netrc.hpp"
#include "yv/redacted.hpp"
#include "yv/static.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace fs = std::filesystem;

namespace yv::auth {

// ============================================================
// Credentials types
// ============================================================

/// Masked password type (redacted as `****` in formatting).
class Password {
public:
    Password() = default;
    explicit Password(std::string s) : _value(std::move(s)) {}
    const std::string& str() const noexcept { return _value; }
    bool empty() const noexcept { return _value.empty(); }
    explicit operator bool() const noexcept { return !empty(); }
    bool operator==(const Password&) const = default;
private:
    std::string _value;
};

/// Masked token type.
class Token {
public:
    Token() = default;
    explicit Token(std::vector<uint8_t> data) : _data(std::move(data)) {}
    explicit Token(std::string s) : _data(s.begin(), s.end()) {}
    const std::vector<uint8_t>& data() const noexcept { return _data; }
    bool empty() const noexcept { return _data.empty(); }
    std::string as_string() const { return std::string(_data.begin(), _data.end()); }
    bool operator==(const Token&) const = default;
private:
    std::vector<uint8_t> _data;
};

/// Username with empty-is-none semantics (parity with uv-auth::Username).
class Username {
public:
    Username() = default;
    explicit Username(std::optional<std::string> s) : _value(std::move(s)) {
        if (_value && _value->empty()) _value.reset();
    }
    static Username none() { return Username(); }
    static Username from(std::string_view sv) { return Username(std::string(sv)); }
    bool is_none() const noexcept { return !_value.has_value(); }
    bool is_some() const noexcept { return _value.has_value(); }
    std::optional<std::string_view> as_deref() const {
        return _value ? std::optional<std::string_view>(*_value) : std::nullopt;
    }
    const std::optional<std::string>& value() const noexcept { return _value; }
    bool operator==(const Username&) const = default;
    bool operator<(const Username& o) const { return _value < o._value; }
private:
    std::optional<std::string> _value;
};

/// Error thrown when URL credentials contain invalid UTF-8 percent-decoding.
class CredentialsFromUrlError : public std::runtime_error {
public:
    enum class Kind { InvalidUsernameUtf8, InvalidPasswordUtf8 };
    CredentialsFromUrlError(Kind kind, const std::string& msg)
        : std::runtime_error(msg), kind_(kind) {}
    Kind kind() const noexcept { return kind_; }
private:
    Kind kind_;
};

/// Full credentials: Basic (user + optional pass), Bearer (token), or explicit Header.
class Credentials {
public:
    enum class Kind { Basic, Bearer, Header };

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

    static Credentials header(std::string name, std::string value) {
        Credentials c;
        c._kind = Kind::Header;
        c._header_name = std::move(name);
        c._header_value = std::move(value);
        return c;
    }

    Kind kind() const noexcept { return _kind; }
    const Username& username_obj() const noexcept { return _username; }
    const Username& username_field() const noexcept { return _username; }
    const Password& password() const noexcept { return _password; }
    const Token& token() const noexcept { return _token; }
    const std::string& header_name() const noexcept { return _header_name; }
    const std::string& header_value() const noexcept { return _header_value; }

    /// Returns username string if Basic with non-empty username, else nullopt.
    std::optional<std::string_view> username() const {
        if (_kind == Kind::Basic) return _username.as_deref();
        return std::nullopt;
    }

    /// Returns password string if Basic with password, else nullopt.
    std::optional<std::string_view> password_str() const {
        if (_kind == Kind::Basic && !_password.empty()) return _password.str();
        return std::nullopt;
    }

    bool is_authenticated() const {
        switch (_kind) {
            case Kind::Basic: return !_password.empty();
            case Kind::Bearer: return !_token.empty();
            case Kind::Header: return !_header_name.empty() && !_header_value.empty();
        }
        return false;
    }

    bool is_empty() const {
        switch (_kind) {
            case Kind::Basic: return _username.is_none() && _password.empty();
            case Kind::Bearer: return _token.empty();
            case Kind::Header: return _header_name.empty() && _header_value.empty();
        }
        return true;
    }

    /// Build HTTP Authorization / custom header value (parity with uv-auth::to_header_value).
    std::optional<std::string> to_header_value() const;
    std::optional<std::pair<std::string, std::string>> to_http_header() const;

    /// Apply credentials to a mutable HTTP header map.
    void apply_to_headers(std::map<std::string, std::string>& headers) const;

    /// Return redacted display representation.
    std::string redact() const;

    /// Extract credentials from a URL string.
    static std::optional<Credentials> from_url(std::string_view url);

    /// Extract credentials from a DisplaySafeUrl (percent-decoding userinfo).
    static std::optional<Credentials> from_url(const DisplaySafeUrl& url);

    /// Extract credentials from an HTTP request Authorization header value.
    static std::optional<Credentials> from_header_value(std::string_view header);

    /// Extract credentials from a .netrc wrapper for a URL.
    static std::optional<Credentials> from_netrc(std::string_view url, const class Netrc& netrc);
    static std::optional<Credentials> from_netrc(const yv::netrc::Netrc& netrc,
                                                 const DisplaySafeUrl& url,
                                                 std::optional<std::string_view> username = std::nullopt);

    /// Extract credentials from environment variables `UV_INDEX_<NAME>_USERNAME` / `_PASSWORD`.
    static std::optional<Credentials> from_env(std::string_view name);

    bool operator==(const Credentials&) const = default;
private:
    Credentials() = default;
    Kind _kind = Kind::Basic;
    Username _username;
    Password _password;
    Token _token;
    std::string _header_name;
    std::string _header_value;
};

// ============================================================
// Authentication wrapper
// ============================================================

class Authentication {
public:
    explicit Authentication(Credentials creds) : _credentials(std::move(creds)) {}

    const Credentials& credentials() const noexcept { return _credentials; }
    std::optional<std::string_view> username() const { return _credentials.username(); }
    std::optional<std::string_view> password() const { return _credentials.password_str(); }
    const Token& token() const noexcept { return _credentials.token(); }
    bool is_authenticated() const { return _credentials.is_authenticated(); }
    bool is_empty() const { return _credentials.is_empty(); }
    Username to_username() const { return _credentials.username_obj(); }
    std::string to_basic_header() const;
    std::string to_bearer_header() const;
    void apply_to_headers(std::map<std::string, std::string>& headers) const {
        _credentials.apply_to_headers(headers);
    }

private:
    Credentials _credentials;
};

// ============================================================
// Realm / RealmRef (RFC 7235 §2.2, RFC 7230 §5.5)
// ============================================================

class Realm {
public:
    Realm() = default;
    Realm(std::string scheme, std::optional<std::string> host, std::optional<uint16_t> port)
        : _scheme(std::move(scheme)), _host(std::move(host)), _port(port) {}

    static Realm from_url(std::string_view url);
    static Realm from_url(const DisplaySafeUrl& url);

    const std::string& scheme() const noexcept { return _scheme; }
    const std::optional<std::string>& host() const noexcept { return _host; }
    std::optional<uint16_t> port() const noexcept { return _port; }

    std::string to_string() const;

    bool is_subdomain_of(const Realm& other) const;

    bool operator==(const Realm&) const = default;
    bool operator<(const Realm& o) const {
        if (_scheme != o._scheme) return _scheme < o._scheme;
        if (_host != o._host) return _host < o._host;
        return _port < o._port;
    }

private:
    std::string _scheme;
    std::optional<std::string> _host;
    std::optional<uint16_t> _port;
};

/// Zero-allocation reference to a Realm.
struct RealmRef {
    std::string_view scheme;
    std::optional<std::string_view> host;
    std::optional<uint16_t> port;

    static RealmRef from_url(const DisplaySafeUrl& url);
    static RealmRef from_realm(const Realm& realm);
    bool is_subdomain_of(RealmRef other) const;
    std::string to_string() const;

    bool operator==(const RealmRef&) const = default;
    bool operator==(const Realm& other) const;
};

// ============================================================
// Path prefix helpers (uv-auth/src/index.rs)
// ============================================================

/// Strip a complete path-segment prefix and its separating slash from a URL path.
std::optional<std::string_view> strip_path_prefix(std::string_view prefix, std::string_view path);

/// Return true if `prefix` is a complete path-segment prefix of `path`.
bool is_path_prefix(std::string_view prefix, std::string_view path);

// ============================================================
// Service (validated upstream registry URL)
// ============================================================

class ServiceParseError : public std::runtime_error {
public:
    enum class Kind { InvalidUrl, UnsupportedScheme, HttpsRequired };
    ServiceParseError(Kind kind, const std::string& msg, std::string scheme = "")
        : std::runtime_error(msg), kind_(kind), scheme_(std::move(scheme)) {}
    Kind kind() const noexcept { return kind_; }
    const std::string& scheme() const noexcept { return scheme_; }
private:
    Kind kind_;
    std::string scheme_;
};

class Service {
public:
    explicit Service(std::string url) : _url(std::move(url)) {
        try {
            DisplaySafeUrl::parse_relaxed(_url);
        } catch (...) {}
    }
    explicit Service(const DisplaySafeUrl& url) : _url(url.to_raw_string()) {}

    const std::string& url() const noexcept { return _url; }
    std::optional<std::string> host() const;
    std::string_view path() const;
    std::string to_string() const { return _url; }

    /// Validate and parse a service URL (prepends https:// for relative URLs).
    static Service from_url(std::string_view url);
    static std::optional<Service> try_from(std::string_view url);

    /// Validate a DisplaySafeUrl as a Service, returning error message in string variant.
    static std::variant<Service, ServiceParseError> try_from_safe_url(const DisplaySafeUrl& url);

    bool operator==(const Service&) const = default;
    bool operator<(const Service& o) const { return _url < o._url; }

private:
    std::string _url;
};

std::ostream& operator<<(std::ostream& os, const Service& service);

// ============================================================
// AuthScheme & Netrc
// ============================================================

enum class AuthScheme {
    Basic,
    Bearer,
};

class Netrc {
public:
    struct Entry {
        std::string machine;
        std::string login;
        std::string password;
        std::string account;
    };

    Netrc();
    explicit Netrc(const fs::path& path);
    explicit Netrc(yv::netrc::Netrc inner) : _inner(std::move(inner)), _has_inner(true) {}
    std::optional<Entry> find(std::string_view host) const;
    const yv::netrc::Netrc* raw() const { return _has_inner ? &_inner : nullptr; }

private:
    std::vector<Entry> _entries;
    yv::netrc::Netrc _inner;
    bool _has_inner = false;
};

// ============================================================
// LookupError (uv-auth/src/store.rs)
// ============================================================

class LookupError : public std::runtime_error {
public:
    explicit LookupError(std::string url)
        : std::runtime_error("Multiple credentials found for URL `" + url +
                             "`, specify which username to use"),
          url_(std::move(url)) {}

    const std::string& url() const noexcept { return url_; }

private:
    std::string url_;
};

// ============================================================
// TextCredentialStore (persistent TOML credentials.toml, 0600 permissions)
// ============================================================

class TextCredentialStore {
public:
    TextCredentialStore() = default;

    /// Directory for storing credentials (respects UV_CREDENTIALS_DIR, else XDG state).
    static fs::path directory_path();

    /// Path to the default credentials.toml file.
    static fs::path default_file();

    /// Read credentials from a TOML file.
    static TextCredentialStore from_file(const fs::path& path);

    /// Alias for from_file (matches requested `load`).
    static TextCredentialStore load(const fs::path& path) { return from_file(path); }

    /// Get credentials for a URL and optional username.
    ///
    /// Performs exact lookup first, then most-specific complete path-segment prefix match
    /// within the same Realm. Throws LookupError on ambiguous equal-specificity matches.
    std::optional<Credentials> get_credentials(std::string_view url,
                                               std::optional<std::string_view> username = std::nullopt) const;
    std::optional<Credentials> get_credentials(const DisplaySafeUrl& url,
                                               std::optional<std::string_view> username = std::nullopt) const;

    /// Store credentials (replaces existing entry for same service + username).
    void insert(const Service& service, Credentials creds);

    /// Alias for insert (matches requested `store`).
    void store(const Service& service, Credentials creds) { insert(service, std::move(creds)); }

    /// Remove credentials for service + username.
    void remove(const Service& service, const Username& username);

    /// Alias for remove (matches requested `delete`).
    void remove(const Service& service, std::optional<std::string_view> username = std::nullopt) {
        remove(service, Username(username ? std::optional<std::string>(std::string(*username)) : std::nullopt));
    }

    /// Remove all credentials matching a URL/username (powers `yv auth logout`).
    bool remove_for_url(std::string_view url, std::optional<std::string_view> username = std::nullopt);

    /// List all stored (service, credentials) pairs.
    std::vector<std::pair<Service, Credentials>> list() const;

    /// Write credentials to TOML file with 0600 permissions on Unix and atomic rename.
    void write(const fs::path& path) const;

    /// Serialize to TOML string.
    std::string to_toml_string() const;

    bool empty() const noexcept { return _entries.empty(); }
    std::size_t size() const noexcept { return _entries.size(); }

    bool operator==(const TextCredentialStore& o) const {
        if (_entries.size() != o._entries.size()) return false;
        for (const auto& e : _entries) {
            bool found = false;
            for (const auto& oe : o._entries) {
                if (e.service == oe.service && e.credentials == oe.credentials) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
        return true;
    }

private:
    struct Entry {
        Service service;
        Credentials credentials;
    };
    std::vector<Entry> _entries;
};

/// Alias for upstream naming parity.
using TextStore = TextCredentialStore;

// ============================================================
// KeyringProvider compatibility layer + factory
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
    virtual std::optional<Credentials> get_credentials(std::string_view service_name,
                                                       std::optional<std::string_view> username) {
        (void)username;
        return get_credentials(service_name);
    }
    virtual bool set_credentials(std::string_view service_name, const Credentials& creds) = 0;
    virtual bool delete_credentials(std::string_view service_name) = 0;
    virtual std::optional<bool> store_url(const DisplaySafeUrl& url,
                                          const Credentials& creds) {
        (void)url; (void)creds;
        return std::nullopt;
    }
    virtual bool remove_url(const DisplaySafeUrl& url, std::string_view username) {
        (void)url; (void)username;
        return false;
    }
};

std::unique_ptr<KeyringProvider> create_keyring_provider(KeyringProviderType type = KeyringProviderType::Auto);

// ============================================================
// CredentialSource
// ============================================================

enum class CredentialSource {
    Url,
    InMemoryCache,
    Environment,
    TextStore,
    Netrc,
    Keyring,
    Pyx,
};

// ============================================================
// AuthPolicy (uv-auth/src/index.rs) + legacy compatibility aliases
// ============================================================

enum class AuthPolicy {
    Auto,
    Always,
    Never,
    // Legacy aliases for backwards compatibility
    AllowUnauthenticated = Auto,
    RequireAuthenticated = Always,
};

std::string to_string(AuthPolicy policy);
std::ostream& operator<<(std::ostream& os, AuthPolicy policy);

// ============================================================
// Index & Indexes
// ============================================================

struct Index {
    std::string url;
    std::string root_url;
    AuthPolicy auth_policy = AuthPolicy::Auto;

    bool is_prefix_for(const DisplaySafeUrl& req_url) const;
};

class Indexes {
public:
    void insert(std::string url, AuthPolicy policy);
    void insert(Index index);
    AuthPolicy get(std::string_view url) const;
    const Index* index_for(const DisplaySafeUrl& url) const;
private:
    std::map<std::string, AuthPolicy, std::less<>> _policies;
    std::vector<Index> _indexes;
};

// ============================================================
// CredentialsCache (in-memory auth cache with URL trie)
// ============================================================

class CredentialsCache {
public:
    CredentialsCache() = default;

    bool store_credentials_from_url(std::string_view url);
    bool store_credentials_from_url(const DisplaySafeUrl& url);
    void store_credentials(std::string_view url, Credentials creds);
    void store_credentials(const DisplaySafeUrl& url, Credentials creds);

    std::optional<std::shared_ptr<const Authentication>> get_realm(const Realm& realm,
                                                                  const Username& username) const;
    std::optional<std::shared_ptr<const Authentication>> get_url(std::string_view url,
                                                                const Username& username) const;
    std::optional<std::shared_ptr<const Authentication>> get_url(const DisplaySafeUrl& url,
                                                                const Username& username) const;

    void insert(std::string_view url, std::shared_ptr<const Authentication> auth);
    void insert(const DisplaySafeUrl& url, std::shared_ptr<const Authentication> auth);

private:
    std::map<std::pair<Realm, Username>, std::shared_ptr<const Authentication>> _realms;
    struct TrieNode {
        std::map<std::string, std::unique_ptr<TrieNode>, std::less<>> children;
        std::optional<std::shared_ptr<const Authentication>> value;
    };
    TrieNode _url_trie;
};

// ============================================================
// AccessToken & PyxTokenStore
// ============================================================

struct AccessToken {
    std::string token;
    std::chrono::system_clock::time_point expires_at;
    bool is_expired() const { return std::chrono::system_clock::now() >= expires_at; }
};

class PyxTokenStore {
public:
    virtual ~PyxTokenStore() = default;
    virtual std::optional<AccessToken> get(std::string_view url) = 0;
    virtual void set(std::string_view url, const AccessToken& token) = 0;
    virtual void remove(std::string_view url) = 0;
};

constexpr int DEFAULT_PYX_TOLERANCE_SECS = 300;

// ============================================================
// OIDC token decoder (uv-auth/src/oidc.rs)
// ============================================================

class OidcTokenError : public std::runtime_error {
public:
    enum class Kind { Format, Encoding, Claims };
    OidcTokenError(Kind kind, const std::string& msg)
        : std::runtime_error(msg), kind_(kind) {}
    Kind kind() const noexcept { return kind_; }
private:
    Kind kind_;
};

/// Decode claims JSON of an OIDC JWT without verifying its signature.
std::string decode_oidc_token_json(std::string_view token);

// ============================================================
// CredentialsPrompt (uv-auth/src/prompt.rs)
// ============================================================

class CredentialsPrompt {
public:
    using Callback = std::function<std::optional<Credentials>()>;

    explicit CredentialsPrompt(Callback cb) : _callback(std::move(cb)) {}

    std::optional<Credentials> prompt();
    std::optional<Credentials> credentials() const;
    bool was_unavailable() const { return _attempted && !_credentials.has_value(); }

private:
    Callback _callback;
    mutable std::mutex _mutex;
    bool _attempted = false;
    std::optional<Credentials> _credentials;
};

// ============================================================
// AuthMiddleware (full multi-layer lookup & HTTP retry handling)
// ============================================================

/// Request descriptor for HTTP authentication middleware.
struct AuthRequest {
    std::string url;
    std::string method = "GET";
    std::map<std::string, std::string> headers; // case-preserving header map
};

/// Result of middleware request preparation.
struct AuthRequestOutcome {
    AuthRequest request;
    CredentialSource source = CredentialSource::InMemoryCache;
    bool authenticated = false;
};

class AuthMiddleware {
public:
    struct Config {
        std::optional<fs::path> netrc_path;
        bool use_text_store = true;
        std::optional<fs::path> text_store_path;
        KeyringProviderType keyring = KeyringProviderType::Disabled;
        AuthPolicy default_policy = AuthPolicy::Auto;
        std::optional<std::string> publish_token; // UV_PUBLISH_TOKEN
        std::optional<std::string> env_index_name; // for UV_INDEX_<NAME>_USERNAME/PASSWORD
        std::vector<Index> indexes;
        bool only_authenticated = false;
        std::shared_ptr<CredentialsPrompt> credentials_prompt;
    };

    explicit AuthMiddleware(Config config);
    AuthMiddleware() : AuthMiddleware(Config{}) {}

    /// Authenticate a URL: returns optional Authorization header value.
    std::optional<std::string> authenticate(std::string_view url, std::optional<std::string_view> username = std::nullopt);

    /// Authenticate a DisplaySafeUrl with full multi-layer lookup:
    /// URL creds -> in-memory cache -> env vars -> TextStore -> .netrc -> KeyringProvider.
    std::optional<Credentials> lookup_credentials(const DisplaySafeUrl& url,
                                                  std::optional<std::string_view> username = std::nullopt,
                                                  CredentialSource* out_source = nullptr);

    /// Apply authentication to an outgoing HTTP request before sending.
    AuthRequestOutcome prepare_request(const AuthRequest& req);

    /// Handle a 401/403 response: look up credentials, attach headers, and return retry request
    /// if credentials were found (std::nullopt if no credentials / policy Never).
    std::optional<AuthRequest> handle_auth_failure(const AuthRequest& original_request,
                                                   int status_code);

    /// Set credentials for a URL into the in-memory cache.
    void set_credentials(std::string_view url, Credentials creds);
    void set_credentials(const DisplaySafeUrl& url, Credentials creds);

    /// Reload netrc from disk.
    void reload_netrc();

    /// Reload text credential store from disk.
    void reload_text_store();

    /// Get the credentials cache.
    CredentialsCache& cache() { return _cache; }
    const CredentialsCache& cache() const { return _cache; }

    /// Get configured indexes.
    const Indexes& indexes() const { return _indexes; }

private:
    std::optional<Credentials> fetch_external_credentials(const DisplaySafeUrl& url,
                                                          std::optional<std::string_view> username,
                                                          const Index* index,
                                                          AuthPolicy policy,
                                                          CredentialSource* out_source);

    Config _config;
    CredentialsCache _cache;
    std::optional<Netrc> _netrc;
    std::optional<yv::netrc::Netrc> _raw_netrc;
    std::optional<TextCredentialStore> _text_store;
    std::unique_ptr<KeyringProvider> _keyring;
    Indexes _indexes;
};

// ============================================================
// Header encoding helpers (RFC 7617 / RFC 6750)
// ============================================================

std::string base64_encode(std::string_view input);
std::optional<std::string> base64_decode(std::string_view input);
std::string base64url_encode_no_pad(std::string_view input);
std::optional<std::string> base64url_decode_no_pad(std::string_view input);

inline std::string basic_auth_header(std::string_view username, std::string_view password) {
    std::string combined(username);
    combined += ':';
    combined += password;
    return "Basic " + base64_encode(combined);
}

inline std::string bearer_auth_header(std::string_view token) {
    return "Bearer " + std::string(token);
}

/// Utility: case-insensitive HTTP header map lookup.
std::optional<std::string> find_header(const std::map<std::string, std::string>& headers,
                                       std::string_view name);

} // namespace yv::auth
