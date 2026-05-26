#pragma once

#include <string>
#include <string_view>
#include <optional>
#include <chrono>
#include <cstdint>

namespace yv::statics {

// === EnvVar constants (all UV_ env vars) ===

struct EnvVars {
    static constexpr std::string_view UV = "UV";
    static constexpr std::string_view UV_OFFLINE = "UV_OFFLINE";
    static constexpr std::string_view UV_DEFAULT_INDEX = "UV_DEFAULT_INDEX";
    static constexpr std::string_view UV_INDEX = "UV_INDEX";
    static constexpr std::string_view UV_INDEX_URL = "UV_INDEX_URL";
    static constexpr std::string_view UV_EXTRA_INDEX_URL = "UV_EXTRA_INDEX_URL";
    static constexpr std::string_view UV_FIND_LINKS = "UV_FIND_LINKS";
    static constexpr std::string_view UV_NO_SOURCES = "UV_NO_SOURCES";
    static constexpr std::string_view UV_CACHE_DIR = "UV_CACHE_DIR";
    static constexpr std::string_view UV_CREDENTIALS_DIR = "UV_CREDENTIALS_DIR";
    static constexpr std::string_view UV_NO_CACHE = "UV_NO_CACHE";
    static constexpr std::string_view UV_RESOLUTION = "UV_RESOLUTION";
    static constexpr std::string_view UV_PRERELEASE = "UV_PRERELEASE";
    static constexpr std::string_view UV_FORK_STRATEGY = "UV_FORK_STRATEGY";
    static constexpr std::string_view UV_SYSTEM_PYTHON = "UV_SYSTEM_PYTHON";
    static constexpr std::string_view UV_PYTHON = "UV_PYTHON";
    static constexpr std::string_view UV_BREAK_SYSTEM_PACKAGES = "UV_BREAK_SYSTEM_PACKAGES";
    static constexpr std::string_view UV_NATIVE_TLS = "UV_NATIVE_TLS";
    static constexpr std::string_view UV_SYSTEM_CERTS = "UV_SYSTEM_CERTS";
    static constexpr std::string_view UV_INDEX_STRATEGY = "UV_INDEX_STRATEGY";
    static constexpr std::string_view UV_REQUIRE_HASHES = "UV_REQUIRE_HASHES";
    static constexpr std::string_view UV_CONSTRAINT = "UV_CONSTRAINT";
    static constexpr std::string_view UV_BUILD_CONSTRAINT = "UV_BUILD_CONSTRAINT";
    static constexpr std::string_view UV_OVERRIDE = "UV_OVERRIDE";
    static constexpr std::string_view UV_EXCLUDE = "UV_EXCLUDE";
    static constexpr std::string_view UV_LINK_MODE = "UV_LINK_MODE";
    static constexpr std::string_view UV_NO_BUILD_ISOLATION = "UV_NO_BUILD_ISOLATION";
    static constexpr std::string_view UV_CUSTOM_COMPILE_COMMAND = "UV_CUSTOM_COMPILE_COMMAND";
    static constexpr std::string_view UV_KEYRING_PROVIDER = "UV_KEYRING_PROVIDER";
    static constexpr std::string_view UV_CONFIG_FILE = "UV_CONFIG_FILE";
    static constexpr std::string_view UV_NO_CONFIG = "UV_NO_CONFIG";
    static constexpr std::string_view UV_NO_SYSTEM_CONFIG = "UV_NO_SYSTEM_CONFIG";
    static constexpr std::string_view UV_ISOLATED = "UV_ISOLATED";
    static constexpr std::string_view UV_EXCLUDE_NEWER = "UV_EXCLUDE_NEWER";
    static constexpr std::string_view UV_PYTHON_PREFERENCE = "UV_PYTHON_PREFERENCE";
    static constexpr std::string_view UV_MANAGED_PYTHON = "UV_MANAGED_PYTHON";
    static constexpr std::string_view UV_NO_MANAGED_PYTHON = "UV_NO_MANAGED_PYTHON";
    static constexpr std::string_view UV_PYTHON_DOWNLOADS = "UV_PYTHON_DOWNLOADS";
    static constexpr std::string_view UV_LIBC = "UV_LIBC";
    static constexpr std::string_view UV_COMPILE_BYTECODE = "UV_COMPILE_BYTECODE";
    static constexpr std::string_view UV_COMPILE_BYTECODE_TIMEOUT = "UV_COMPILE_BYTECODE_TIMEOUT";
    static constexpr std::string_view UV_NO_EDITABLE = "UV_NO_EDITABLE";
    static constexpr std::string_view UV_DEV = "UV_DEV";
    static constexpr std::string_view UV_NO_DEV = "UV_NO_DEV";
    static constexpr std::string_view UV_NO_GROUP = "UV_NO_GROUP";
    static constexpr std::string_view UV_NO_DEFAULT_GROUPS = "UV_NO_DEFAULT_GROUPS";
    static constexpr std::string_view UV_NO_BINARY = "UV_NO_BINARY";
    static constexpr std::string_view UV_NO_BINARY_PACKAGE = "UV_NO_BINARY_PACKAGE";
    static constexpr std::string_view UV_NO_BUILD = "UV_NO_BUILD";
    static constexpr std::string_view UV_NO_BUILD_PACKAGE = "UV_NO_BUILD_PACKAGE";
    static constexpr std::string_view UV_NO_SOURCES_PACKAGE = "UV_NO_SOURCES_PACKAGE";
    static constexpr std::string_view UV_PUBLISH_URL = "UV_PUBLISH_URL";
    static constexpr std::string_view UV_PUBLISH_TOKEN = "UV_PUBLISH_TOKEN";
    static constexpr std::string_view UV_PUBLISH_INDEX = "UV_PUBLISH_INDEX";
    static constexpr std::string_view UV_PUBLISH_USERNAME = "UV_PUBLISH_USERNAME";
    static constexpr std::string_view UV_PUBLISH_PASSWORD = "UV_PUBLISH_PASSWORD";
    static constexpr std::string_view UV_PUBLISH_CHECK_URL = "UV_PUBLISH_CHECK_URL";
    static constexpr std::string_view UV_PUBLISH_NO_ATTESTATIONS = "UV_PUBLISH_NO_ATTESTATIONS";
    static constexpr std::string_view UV_NO_SYNC = "UV_NO_SYNC";
    static constexpr std::string_view UV_LOCKED = "UV_LOCKED";
    static constexpr std::string_view UV_FROZEN = "UV_FROZEN";
    static constexpr std::string_view UV_PREVIEW = "UV_PREVIEW";
    static constexpr std::string_view UV_PREVIEW_FEATURES = "UV_PREVIEW_FEATURES";
    static constexpr std::string_view UV_GITHUB_TOKEN = "UV_GITHUB_TOKEN";
    static constexpr std::string_view UV_NO_VERIFY_HASHES = "UV_NO_VERIFY_HASHES";
    static constexpr std::string_view UV_INSECURE_HOST = "UV_INSECURE_HOST";
    static constexpr std::string_view UV_INSECURE_NO_ZIP_VALIDATION = "UV_INSECURE_NO_ZIP_VALIDATION";
    static constexpr std::string_view UV_CONCURRENT_DOWNLOADS = "UV_CONCURRENT_DOWNLOADS";
    static constexpr std::string_view UV_CONCURRENT_BUILDS = "UV_CONCURRENT_BUILDS";
    static constexpr std::string_view UV_CONCURRENT_INSTALLS = "UV_CONCURRENT_INSTALLS";
    static constexpr std::string_view UV_NO_PROGRESS = "UV_NO_PROGRESS";
    static constexpr std::string_view UV_TOOL_DIR = "UV_TOOL_DIR";
    static constexpr std::string_view UV_TOOL_BIN_DIR = "UV_TOOL_BIN_DIR";
    static constexpr std::string_view UV_INIT_BARE = "UV_INIT_BARE";
    static constexpr std::string_view UV_INIT_BUILD_BACKEND = "UV_INIT_BUILD_BACKEND";
    static constexpr std::string_view UV_PROJECT_ENVIRONMENT = "UV_PROJECT_ENVIRONMENT";
    static constexpr std::string_view UV_PYTHON_BIN_DIR = "UV_PYTHON_BIN_DIR";
    static constexpr std::string_view UV_PYTHON_INSTALL_DIR = "UV_PYTHON_INSTALL_DIR";
    static constexpr std::string_view UV_PYTHON_INSTALL_BIN = "UV_PYTHON_INSTALL_BIN";
    static constexpr std::string_view UV_PYTHON_INSTALL_REGISTRY = "UV_PYTHON_INSTALL_REGISTRY";
    static constexpr std::string_view UV_PYTHON_NO_REGISTRY = "UV_PYTHON_NO_REGISTRY";
    static constexpr std::string_view UV_PYTHON_DOWNLOADS_JSON_URL = "UV_PYTHON_DOWNLOADS_JSON_URL";
    static constexpr std::string_view UV_PYTHON_CACHE_DIR = "UV_PYTHON_CACHE_DIR";
    static constexpr std::string_view UV_PYTHON_INSTALL_MIRROR = "UV_PYTHON_INSTALL_MIRROR";
    static constexpr std::string_view UV_PYPY_INSTALL_MIRROR = "UV_PYPY_INSTALL_MIRROR";
    static constexpr std::string_view UV_ASTRAL_MIRROR_URL = "UV_ASTRAL_MIRROR_URL";
    static constexpr std::string_view UV_PYTHON_CPYTHON_BUILD = "UV_PYTHON_CPYTHON_BUILD";
    static constexpr std::string_view UV_LOCK_TIMEOUT = "UV_LOCK_TIMEOUT";
    static constexpr std::string_view DEPENDABOT = "DEPENDABOT";
};

// === Astral mirror support ===

constexpr std::string_view ASTRAL_MIRROR_BASE_URL = "https://releases.astral.sh";

/// Read the user-configured Astral mirror URL from the environment
inline std::optional<std::string> astral_mirror_url_from_env() {
    const char* val = std::getenv(EnvVars::UV_ASTRAL_MIRROR_URL.data());
    if (!val || val[0] == '\0') return std::nullopt;
    return std::string(val);
}

/// Return the effective Astral mirror base URL
inline std::string astral_mirror_base_url(std::optional<std::string_view> astral_mirror_url = std::nullopt) {
    if (astral_mirror_url && !astral_mirror_url->empty()) {
        std::string s(*astral_mirror_url);
        while (!s.empty() && s.back() == '/') s.pop_back();
        return s;
    }
    return std::string(ASTRAL_MIRROR_BASE_URL);
}

/// Filter empty URLs
inline std::optional<std::string_view> custom_astral_mirror_url(std::optional<std::string_view> url) {
    if (url && !url->empty()) return url;
    return std::nullopt;
}

// === Boolish env var parsing ===

/// Parse a boolean environment variable (values: y/yes/t/true/on/1 vs n/no/f/false/off/0).
/// Returns std::nullopt if unset.
inline std::optional<bool> parse_boolish_environment_variable(std::string_view name) {
    const char* raw = std::getenv(name.data());
    if (!raw) return std::nullopt;

    std::string value;
    for (const char* p = raw; *p; ++p)
        value.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));

    if (value == "y" || value == "yes" || value == "t" || value == "true" || value == "on" || value == "1")
        return true;
    if (value == "n" || value == "no" || value == "f" || value == "false" || value == "off" || value == "0")
        return false;

    // Invalid value - the Rust impl returns an error; we throw
    throw std::runtime_error(
        std::string("Failed to parse environment variable `") + std::string(name) +
        "` with invalid value `" + raw + "`"
    );
}

} // namespace yv::statics
