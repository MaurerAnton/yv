#pragma once

#include "yv/redacted.hpp"

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace yv::keyring {

/// Error categories ported from uv-keyring/src/error.rs.
enum class KeyringErrorKind {
    PlatformFailure,
    NoStorageAccess,
    NoEntry,
    BadEncoding,
    TooLong,
    Invalid,
    Ambiguous,
    NoDefaultCredentialBuilder,
};

class KeyringError : public std::runtime_error {
public:
    KeyringError(KeyringErrorKind kind, std::string message, std::vector<uint8_t> raw_bytes = {})
        : std::runtime_error(std::move(message)), kind_(kind), raw_bytes_(std::move(raw_bytes)) {}

    KeyringErrorKind kind() const noexcept { return kind_; }
    const std::vector<uint8_t>& raw_bytes() const noexcept { return raw_bytes_; }

private:
    KeyringErrorKind kind_;
    std::vector<uint8_t> raw_bytes_;
};

/// Validate UTF-8 and return password string (parity with uv-keyring::error::decode_password).
std::string decode_password(const std::vector<uint8_t>& bytes);

/// Keyring provider backend selection.
enum class KeyringProviderType {
    Disabled,
    Subprocess,
};

/// Credentials returned by a keyring lookup.
struct Credentials {
    std::string username;
    std::string password;

    bool operator==(const Credentials&) const = default;
};

/// Subprocess execution result for the `keyring` CLI.
struct SubprocessOutput {
    bool spawned = false;
    bool timed_out = false;
    bool success = false;
    int exit_code = -1;
    std::string stdout_data;
    std::string stderr_data;
    std::string diagnostic;
};

/// Run external `keyring` CLI safely via POSIX pipe/fork/execvp/waitpid (zero std::system).
SubprocessOutput run_keyring_subprocess(
    const std::string& executable,
    const std::vector<std::string>& args,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(10000));

/// Thread-safe keyring provider with positive/negative caching and subprocess support.
class KeyringProvider {
public:
    using Backend = KeyringProviderType;

    explicit KeyringProvider(KeyringProviderType type = KeyringProviderType::Disabled,
                             std::chrono::milliseconds timeout = std::chrono::milliseconds(10000));

    KeyringProvider(const KeyringProvider& other) {
        std::lock_guard<std::mutex> lk(other.mutex_);
        type_ = other.type_;
        timeout_ = other.timeout_;
        executable_ = other.executable_;
        mock_entries_ = other.mock_entries_;
        cache_ = other.cache_;
        last_warning_ = other.last_warning_;
    }

    KeyringProvider& operator=(const KeyringProvider& other) {
        if (this != &other) {
            std::scoped_lock lk(mutex_, other.mutex_);
            type_ = other.type_;
            timeout_ = other.timeout_;
            executable_ = other.executable_;
            mock_entries_ = other.mock_entries_;
            cache_ = other.cache_;
            last_warning_ = other.last_warning_;
        }
        return *this;
    }

    KeyringProvider(KeyringProvider&& other) noexcept {
        std::lock_guard<std::mutex> lk(other.mutex_);
        type_ = other.type_;
        timeout_ = other.timeout_;
        executable_ = std::move(other.executable_);
        mock_entries_ = std::move(other.mock_entries_);
        cache_ = std::move(other.cache_);
        last_warning_ = std::move(other.last_warning_);
    }

    KeyringProvider& operator=(KeyringProvider&& other) noexcept {
        if (this != &other) {
            std::scoped_lock lk(mutex_, other.mutex_);
            type_ = other.type_;
            timeout_ = other.timeout_;
            executable_ = std::move(other.executable_);
            mock_entries_ = std::move(other.mock_entries_);
            cache_ = std::move(other.cache_);
            last_warning_ = std::move(other.last_warning_);
        }
        return *this;
    }

    /// Create a disabled provider.
    static KeyringProvider disabled() {
        return KeyringProvider(KeyringProviderType::Disabled);
    }

    /// Create a subprocess-backed provider invoking the `keyring` CLI.
    static KeyringProvider subprocess(std::chrono::milliseconds timeout = std::chrono::milliseconds(10000)) {
        return KeyringProvider(KeyringProviderType::Subprocess, timeout);
    }

    /// Create an in-memory mock provider seeded with (service, username, password) triples.
    static KeyringProvider dummy(std::vector<std::tuple<std::string, std::string, std::string>> entries);

    KeyringProviderType type() const noexcept { return type_; }
    bool is_disabled() const noexcept { return type_ == KeyringProviderType::Disabled; }

    /// Fetch credentials for a URL and optional username.
    ///
    /// Checks:
    /// 1. Full URL string (`url.as_str()`)
    /// 2. Host (or host:port if explicit port present)
    /// 3. For non-HTTPS schemes: `scheme://host[:port]`
    std::optional<Credentials> fetch(const DisplaySafeUrl& url,
                                     std::optional<std::string_view> username = std::nullopt);

    /// Fetch raw (username, password) for an exact service name.
    std::optional<Credentials> fetch_service(std::string_view service_name,
                                             std::optional<std::string_view> username = std::nullopt);

    /// Store credentials for a URL. Returns false for Disabled/Subprocess (unsupported).
    std::optional<bool> store(const DisplaySafeUrl& url, const std::string& username, const std::string& password);

    /// Remove credentials for a URL and username.
    bool remove(const DisplaySafeUrl& url, std::string_view username);

    /// Clear the in-memory lookup cache.
    void clear_cache();

    /// Access last warning diagnostic (e.g., `--mode creds` unsupported).
    const std::string& last_warning() const noexcept { return last_warning_; }

private:
    struct CacheKey {
        std::string service;
        std::optional<std::string> username;

        bool operator==(const CacheKey&) const = default;
    };

    struct CacheKeyHash {
        std::size_t operator()(const CacheKey& k) const noexcept {
            std::size_t h1 = std::hash<std::string>{}(k.service);
            std::size_t h2 = k.username ? std::hash<std::string>{}(*k.username) + 1 : 0;
            return h1 ^ (h2 * 0x9e3779b97f4a7c15ULL);
        }
    };

    std::optional<Credentials> fetch_subprocess(std::string_view service_name,
                                                std::optional<std::string_view> username);
    std::optional<Credentials> fetch_mock(std::string_view service_name,
                                          std::optional<std::string_view> username);

    KeyringProviderType type_;
    std::chrono::milliseconds timeout_;
    std::string executable_ = "keyring";
    std::vector<std::tuple<std::string, std::string, std::string>> mock_entries_;
    std::unordered_map<CacheKey, std::optional<Credentials>, CacheKeyHash> cache_;
    mutable std::mutex mutex_;
    std::string last_warning_;
};

/// Native-style entry abstraction ported from uv-keyring::Entry.
class Entry {
public:
    Entry(std::string target, std::string service, std::string user);

    static Entry create(std::string service, std::string user) {
        return Entry("default", std::move(service), std::move(user));
    }

    const std::string& target() const noexcept { return target_; }
    const std::string& service() const noexcept { return service_; }
    const std::string& user() const noexcept { return user_; }

    std::vector<uint8_t> get_secret() const;
    std::string get_password() const;
    void set_secret(const std::vector<uint8_t>& secret);
    void set_password(const std::string& password);
    void delete_credential();

private:
    std::string target_;
    std::string service_;
    std::string user_;
};

} // namespace yv::keyring
