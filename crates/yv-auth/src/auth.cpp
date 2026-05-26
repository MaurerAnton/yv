#include "yv/auth.hpp"
#include <sstream>
#include <cstring>
#include <regex>

namespace yv::auth {

// ============================================================
// Credentials
// ============================================================

std::optional<Credentials> Credentials::from_url(std::string_view url) {
    // Parse https://user:pass@host/...
    auto scheme_end = url.find("://");
    if (scheme_end == std::string_view::npos) return std::nullopt;
    auto rest = url.substr(scheme_end + 3);
    auto at_pos = rest.find('@');
    if (at_pos == std::string_view::npos) return std::nullopt;

    auto userinfo = rest.substr(0, at_pos);
    auto colon = userinfo.find(':');
    if (colon == std::string_view::npos) {
        // Just a username, no password
        return basic(std::string(userinfo), std::nullopt);
    }
    return basic(std::string(userinfo.substr(0, colon)),
                 std::string(userinfo.substr(colon + 1)));
}

std::optional<Credentials> Credentials::from_netrc(std::string_view /*url*/, const Netrc& netrc) {
    // Simplified: delegate to netrc.find()
    return std::nullopt; // actual matching done in Realm context
}

// ============================================================
// Authentication
// ============================================================

std::string Authentication::to_basic_header() const {
    auto u = _credentials.username().as_deref().value_or("");
    auto p = _credentials.password().str();
    return basic_auth_header(u, p);
}

std::string Authentication::to_bearer_header() const {
    return bearer_auth_header(_credentials.token().as_string());
}

// ============================================================
// Realm
// ============================================================

Realm Realm::from_url(std::string_view urlstr) {
    // Quick URL parsing
    auto scheme_end = urlstr.find("://");
    std::string scheme;
    std::string host;
    std::optional<uint16_t> port;

    if (scheme_end != std::string_view::npos) {
        scheme = urlstr.substr(0, scheme_end);
        auto rest = urlstr.substr(scheme_end + 3);

        // Remove userinfo if present
        auto at = rest.find('@');
        if (at != std::string_view::npos) rest = rest.substr(at + 1);

        // Extract host:port
        auto slash = rest.find('/');
        auto hostpart = (slash != std::string_view::npos) ? rest.substr(0, slash) : rest;

        auto colon = hostpart.rfind(':');
        if (colon != std::string_view::npos) {
            // Check for IPv6 [...]
            auto bracket = hostpart.find(']');
            if (bracket == std::string_view::npos || colon > bracket) {
                host = std::string(hostpart.substr(0, colon));
                port = static_cast<uint16_t>(std::stoi(std::string(hostpart.substr(colon + 1))));
            } else {
                host = std::string(hostpart);
            }
        } else {
            host = std::string(hostpart);
        }
    }

    return Realm(std::move(scheme), host.empty() ? std::nullopt : std::optional(host), port);
}

std::string Realm::to_string() const {
    std::ostringstream ss;
    ss << _scheme << "://";
    if (_host) ss << *_host;
    if (_port) ss << ":" << *_port;
    return ss.str();
}

bool Realm::is_subdomain_of(const Realm& other) const {
    if (other._scheme != _scheme) return false;
    if (other._port != _port) return false;
    if (!other._host || !_host) return false;

    const auto& self_host = *_host;
    const auto& other_host = *other._host;

    if (self_host.size() <= other_host.size()) return false;
    auto suffix = std::string_view(self_host).substr(self_host.size() - other_host.size());
    if (suffix != other_host) return false;
    // Must have a dot before the suffix
    return self_host[self_host.size() - other_host.size() - 1] == '.';
}

// ============================================================
// Service
// ============================================================

std::string_view Service::path() const {
    auto scheme_end = _url.find("://");
    if (scheme_end == std::string::npos) return "/";
    auto rest = std::string_view(_url).substr(scheme_end + 3);
    auto at = rest.find('@');
    if (at != std::string_view::npos) rest = rest.substr(at + 1);
    auto slash = rest.find('/');
    return slash == std::string_view::npos ? std::string_view("/") : rest.substr(slash);
}

std::string Service::to_string() const { return _url; }

Service Service::from_url(std::string_view url) { return Service(std::string(url)); }

std::optional<Service> Service::try_from(std::string_view url) {
    if (url.empty()) return std::nullopt;
    return Service(std::string(url));
}

// ============================================================
// Netrc
// ============================================================

Netrc::Netrc() {
    // Try default locations
    const char* home = std::getenv("HOME");
    if (!home) home = std::getenv("USERPROFILE");
    if (!home) return;

    fs::path p = fs::path(home) / ".netrc";
    if (fs::exists(p)) {
        *this = Netrc(p);
    }
}

Netrc::Netrc(const fs::path& path) {
    std::ifstream f(path);
    if (!f) return;

    std::string line;
    Entry current;
    while (std::getline(f, line)) {
        // Simple netrc parser
        std::istringstream iss(line);
        std::string token;
        while (iss >> token) {
            if (token == "machine") {
                if (!current.machine.empty()) {
                    _entries.push_back(current);
                    current = Entry();
                }
                iss >> current.machine;
            } else if (token == "login") {
                iss >> current.login;
            } else if (token == "password") {
                iss >> current.password;
            } else if (token == "default") {
                current.machine = "*";
            }
        }
    }
    if (!current.machine.empty()) _entries.push_back(current);
}

std::optional<Netrc::Entry> Netrc::find(std::string_view host) const {
    for (const auto& e : _entries) {
        if (e.machine == host) return e;
    }
    // Try default entry
    for (const auto& e : _entries) {
        if (e.machine == "*") return e;
    }
    return std::nullopt;
}

// ============================================================
// TextCredentialStore
// ============================================================

fs::path TextCredentialStore::default_file() {
    const char* dir = std::getenv(yv::statics::EnvVars::UV_CREDENTIALS_DIR.data());
    if (dir && dir[0]) return fs::path(dir) / "credentials.toml";

    const char* home = std::getenv("HOME");
    if (!home) home = std::getenv("USERPROFILE");
    if (!home) return "credentials.toml";

    // XDG state home or ~/.local/state
    const char* xdg = std::getenv("XDG_STATE_HOME");
    fs::path base = xdg ? fs::path(xdg) : fs::path(home) / ".local" / "state";
    return base / "yv" / "credentials.toml";
}

TextCredentialStore TextCredentialStore::from_file(const fs::path& path) {
    TextCredentialStore store;
    std::ifstream f(path);
    if (!f) return store;

    // Simplified TOML-like parsing for credentials
    std::string line;
    struct Raw { std::string service; std::string username; std::string password; std::string token; std::string scheme; };
    std::vector<Raw> raws;
    Raw current;

    while (std::getline(f, line)) {
        // Very basic parsing of [[credential]] entries
        if (line.find("[[credential]]") != std::string::npos) {
            if (!current.service.empty()) raws.push_back(current);
            current = Raw();
        } else if (auto eq = line.find('='); eq != std::string::npos) {
            std::string key = line.substr(0, eq);
            std::string value = line.substr(eq + 1);
            // Trim
            while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back()))) key.pop_back();
            while (!key.empty() && std::isspace(static_cast<unsigned char>(key.front()))) key.erase(0, 1);
            while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
            while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) value.erase(0, 1);
            if (!value.empty() && value.front() == '"' && value.back() == '"')
                value = value.substr(1, value.size() - 2);

            if (key == "service") current.service = value;
            else if (key == "username") current.username = value;
            else if (key == "password") current.password = value;
            else if (key == "token") current.token = value;
            else if (key == "scheme") current.scheme = value;
        }
    }
    if (!current.service.empty()) raws.push_back(current);

    for (auto& r : raws) {
        if (r.scheme == "bearer" || !r.token.empty()) {
            store._entries.push_back({ Service(r.service), Credentials::bearer(r.token) });
        } else {
            store._entries.push_back({
                Service(r.service),
                Credentials::basic(r.username.empty() ? std::nullopt : std::optional(r.username),
                                   r.password.empty() ? std::nullopt : std::optional(r.password))
            });
        }
    }
    return store;
}

std::optional<Credentials> TextCredentialStore::get_credentials(std::string_view url, std::optional<std::string_view> username) const {
    auto req_realm = Realm::from_url(url);
    // Find best matching entry by prefix match
    std::optional<std::pair<size_t, const Credentials*>> best;

    for (const auto& e : _entries) {
        auto entry_realm = Realm::from_url(e.service.url());
        if (!(entry_realm == req_realm)) continue;

        auto entry_path = e.service.path();
        auto req_path = Service::from_url(url).path();
        if (req_path.size() < entry_path.size()) continue;
        if (std::string_view(req_path).substr(0, entry_path.size()) != entry_path) continue;

        if (username.has_value()) {
            auto eu = e.credentials.username().as_deref();
            if (eu != username) continue;
        }

        size_t specificity = entry_path.size();
        if (!best || specificity > best->first)
            best = {specificity, &e.credentials};
    }

    if (best) return *best->second;
    return std::nullopt;
}

void TextCredentialStore::insert(const Service& service, Credentials creds) {
    // Replace existing or add new
    for (auto& e : _entries) {
        if (e.service == service && e.credentials.username() == creds.username()) {
            e.credentials = std::move(creds);
            return;
        }
    }
    _entries.push_back({service, std::move(creds)});
}

void TextCredentialStore::remove(const Service& service, const Username& username) {
    std::erase_if(_entries, [&](const Entry& e) {
        return e.service == service && e.credentials.username() == username;
    });
}

void TextCredentialStore::write(const fs::path& path) const {
    fs::create_directories(path.parent_path());
    std::ofstream f(path);
    if (!f) return;
    for (const auto& e : _entries) {
        f << "[[credential]]\n";
        f << "service = \"" << e.service.to_string() << "\"\n";
        if (e.credentials.kind() == Credentials::Kind::Bearer) {
            f << "scheme = \"bearer\"\n";
            f << "token = \"" << e.credentials.token().as_string() << "\"\n";
        } else {
            f << "scheme = \"basic\"\n";
            if (auto u = e.credentials.username().as_deref())
                f << "username = \"" << *u << "\"\n";
            auto& pw = e.credentials.password();
            if (!pw.empty())
                f << "password = \"" << pw.str() << "\"\n";
        }
        f << "\n";
    }
}

// ============================================================
// KeyringProvider factory
// ============================================================

class NoopKeyringProvider : public KeyringProvider {
    std::optional<Credentials> get_credentials(std::string_view) override { return std::nullopt; }
    bool set_credentials(std::string_view, const Credentials&) override { return false; }
    bool delete_credentials(std::string_view) override { return false; }
};

std::unique_ptr<KeyringProvider> create_keyring_provider(KeyringProviderType type) {
    if (type == KeyringProviderType::Disabled) return std::make_unique<NoopKeyringProvider>();
    // Default: try native, fallback to noop
    return std::make_unique<NoopKeyringProvider>();
}

// ============================================================
// Indexes
// ============================================================

AuthPolicy Indexes::get(std::string_view url) const {
    auto it = _policies.find(url);
    if (it != _policies.end()) return it->second;
    // Try prefix match
    std::string normalized(url);
    while (!normalized.empty()) {
        auto it2 = _policies.find(normalized);
        if (it2 != _policies.end()) return it2->second;
        auto slash = normalized.rfind('/');
        if (slash == std::string::npos) break;
        normalized = normalized.substr(0, slash);
    }
    return AuthPolicy::AllowUnauthenticated;
}

// ============================================================
// CredentialsCache
// ============================================================

bool CredentialsCache::store_credentials_from_url(std::string_view url) {
    auto creds = Credentials::from_url(url);
    if (!creds) return false;
    store_credentials(url, std::move(*creds));
    return true;
}

void CredentialsCache::store_credentials(std::string_view url, Credentials creds) {
    if (creds.is_empty()) return;
    auto auth = std::make_shared<Authentication>(std::move(creds));
    insert(url, std::move(auth));
}

std::optional<std::shared_ptr<const Authentication>> CredentialsCache::get_realm(const Realm& realm, const Username& username) const {
    auto key = std::make_pair(realm, username);
    auto it = _realms.find(key);
    if (it != _realms.end()) return it->second;
    // Try with none username
    if (username.is_some()) {
        auto key2 = std::make_pair(realm, Username::none());
        auto it2 = _realms.find(key2);
        if (it2 != _realms.end()) return it2->second;
    }
    return std::nullopt;
}

std::optional<std::shared_ptr<const Authentication>> CredentialsCache::get_url(std::string_view url, const Username& username) const {
    // Walk the trie
    auto realm = Realm::from_url(url);
    const TrieNode* node = &_url_trie;
    auto realm_str = realm.to_string();
    for (std::string_view component : {std::string_view(realm_str)}) {
        auto it = node->children.find(component);
        if (it == node->children.end()) break;
        node = it->second.get();
        if (node->value) {
            auto auth = *node->value;
            if (username.is_none() || username.as_deref() == auth->username())
                return auth;
        }
    }
    return std::nullopt;
}

void CredentialsCache::insert(std::string_view url, std::shared_ptr<const Authentication> auth) {
    if (!auth || auth->is_empty()) return;

    // Realm cache
    auto realm = Realm::from_url(url);
    auto uname = auth->to_username();
    if (uname.is_some())
        _realms[{realm, uname}] = auth;
    _realms[{realm, Username::none()}] = auth;

    // URL trie
    TrieNode* node = &_url_trie;
    auto realm_str = realm.to_string();
    for (std::string_view component : {std::string_view(realm_str)}) {
        std::string key(component);
        auto [it, inserted] = node->children.try_emplace(key, nullptr);
        if (inserted) it->second = std::make_unique<TrieNode>();
        node = it->second.get();
    }
    node->value = auth;
}

// ============================================================
// AuthMiddleware
// ============================================================

AuthMiddleware::AuthMiddleware(Config config) : _config(std::move(config)) {
    // Load netrc
    if (_config.netrc_path) {
        _netrc.emplace(*_config.netrc_path);
    } else {
        _netrc.emplace(); // default locations
    }

    // Load text store
    if (_config.use_text_store) {
        auto path = _config.text_store_path.value_or(TextCredentialStore::default_file());
        if (fs::exists(path))
            _text_store = TextCredentialStore::from_file(path);
    }

    // Create keyring
    _keyring = create_keyring_provider(_config.keyring);
}

std::optional<std::string> AuthMiddleware::authenticate(std::string_view url) {
    // 1. Check URL credentials
    if (auto creds = Credentials::from_url(url)) {
        auto auth = std::make_shared<Authentication>(std::move(*creds));
        _cache.insert(url, auth);
        return auth->to_basic_header();
    }

    // 2. Check existing cache
    auto realm = Realm::from_url(url);
    if (auto cached = _cache.get_realm(realm, Username::none())) {
        auto auth = *cached;
        if (auth->is_authenticated()) {
            if (!auth->password()) return auth->to_bearer_header();
            return auth->to_basic_header();
        }
    }

    // 3. Check netrc
    if (_netrc) {
        auto host = realm.host().value_or("");
        if (auto entry = _netrc->find(host)) {
            auto creds = Credentials::basic(entry->login, entry->password);
            auto auth = std::make_shared<Authentication>(std::move(creds));
            _cache.insert(url, auth);
            return auth->to_basic_header();
        }
    }

    // 4. Check text store
    if (_text_store) {
        if (auto creds = _text_store->get_credentials(url)) {
            auto auth = std::make_shared<Authentication>(std::move(*creds));
            _cache.insert(url, auth);
            if (!auth->password()) return auth->to_bearer_header();
            return auth->to_basic_header();
        }
    }

    // 5. Check keyring
    if (_keyring) {
        if (auto creds = _keyring->get_credentials(url)) {
            auto auth = std::make_shared<Authentication>(std::move(*creds));
            _cache.insert(url, auth);
            if (!auth->password()) return auth->to_bearer_header();
            return auth->to_basic_header();
        }
    }

    // 6. Check UV_PUBLISH_TOKEN
    if (!_config.publish_token.empty()) {
        auto creds = Credentials::basic("__token__", _config.publish_token);
        auto auth = std::make_shared<Authentication>(std::move(creds));
        return auth->to_basic_header();
    }

    return std::nullopt;
}

void AuthMiddleware::set_credentials(std::string_view url, Credentials creds) {
    _cache.store_credentials(url, std::move(creds));
}

void AuthMiddleware::reload_netrc() {
    if (_config.netrc_path) {
        _netrc.emplace(*_config.netrc_path);
    } else {
        _netrc.emplace();
    }
}

} // namespace yv::auth
