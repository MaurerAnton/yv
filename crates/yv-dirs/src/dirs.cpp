#include "yv/dirs.hpp"
#include "yv/static.hpp"

#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace yv::dirs {

namespace {

std::optional<std::string> get_env_str(const char* name) {
    if (!name) return std::nullopt;
    const char* val = std::getenv(name);
    if (!val || val[0] == '\0') return std::nullopt;
    return std::string(val);
}

std::optional<std::filesystem::path> parse_xdg_path(const std::optional<std::string>& val) {
    if (!val || val->empty()) return std::nullopt;
    std::filesystem::path p(*val);
    // По спецификации XDG относительные пути игнорируются.
    if (!p.is_absolute()) return std::nullopt;
    return p;
}

bool is_macos() {
#if defined(__APPLE__)
    return true;
#else
    return false;
#endif
}

bool is_windows() {
#ifdef _WIN32
    return true;
#else
    return false;
#endif
}

std::optional<std::filesystem::path> choose_base_cache_dir() {
    if (is_windows()) {
        if (auto appdata = get_env_str("LOCALAPPDATA")) {
            return std::filesystem::path(*appdata);
        }
    }
    if (auto xdg = parse_xdg_path(get_env_str(std::string(statics::EnvVars::XDG_CACHE_HOME).c_str()))) {
        return xdg;
    }
    if (is_macos()) {
        if (auto h = get_env_str("HOME")) {
            return std::filesystem::path(*h) / "Library" / "Caches";
        }
    }
    if (auto h = get_env_str("HOME")) {
        return std::filesystem::path(*h) / ".cache";
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> choose_base_data_dir() {
    if (is_windows()) {
        if (auto appdata = get_env_str("APPDATA")) {
            return std::filesystem::path(*appdata);
        }
    }
    if (auto xdg = parse_xdg_path(get_env_str(std::string(statics::EnvVars::XDG_DATA_HOME).c_str()))) {
        return xdg;
    }
    if (is_macos()) {
        if (auto h = get_env_str("HOME")) {
            return std::filesystem::path(*h) / "Library" / "Application Support";
        }
    }
    if (auto h = get_env_str("HOME")) {
        return std::filesystem::path(*h) / ".local" / "share";
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> choose_base_config_dir() {
    if (is_windows()) {
        if (auto appdata = get_env_str("APPDATA")) {
            return std::filesystem::path(*appdata);
        }
    }
    if (auto xdg = parse_xdg_path(get_env_str(std::string(statics::EnvVars::XDG_CONFIG_HOME).c_str()))) {
        return xdg;
    }
    if (is_macos()) {
        if (auto h = get_env_str("HOME")) {
            return std::filesystem::path(*h) / "Library" / "Application Support";
        }
    }
    if (auto h = get_env_str("HOME")) {
        return std::filesystem::path(*h) / ".config";
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> choose_native_cache_dir() {
    if (is_windows()) {
        return choose_base_cache_dir();
    }
    if (is_macos()) {
        if (auto h = get_env_str("HOME")) {
            return std::filesystem::path(*h) / "Library" / "Caches";
        }
    }
    return choose_base_cache_dir();
}

std::optional<std::filesystem::path> choose_native_data_dir() {
    if (is_windows()) {
        return choose_base_data_dir();
    }
    if (is_macos()) {
        if (auto h = get_env_str("HOME")) {
            return std::filesystem::path(*h) / "Library" / "Application Support";
        }
    }
    return choose_base_data_dir();
}

std::optional<std::filesystem::path> locate_system_config_xdg(const std::optional<std::string>& value) {
    std::string config_dirs = (value && !value->empty()) ? *value : "/etc/xdg";
    std::size_t start = 0;
    while (start <= config_dirs.size()) {
        std::size_t colon = config_dirs.find(':', start);
        std::string entry = (colon == std::string::npos)
            ? config_dirs.substr(start)
            : config_dirs.substr(start, colon - start);
        if (!entry.empty()) {
            std::filesystem::path candidate = std::filesystem::path(entry) / "uv" / "uv.toml";
            std::error_code ec;
            if (std::filesystem::is_regular_file(candidate, ec) && !ec) {
                return candidate;
            }
        }
        if (colon == std::string::npos) break;
        start = colon + 1;
    }
    return std::nullopt;
}

} // anonymous namespace

std::filesystem::path home() {
    if (is_windows()) {
        if (auto up = get_env_str("USERPROFILE")) {
            return std::filesystem::path(*up);
        }
    }
    if (auto h = get_env_str("HOME")) {
        return std::filesystem::path(*h);
    }
    return std::filesystem::path(".");
}

std::optional<std::filesystem::path> user_cache_dir() {
    if (auto env = statics::get_env_with_yv_fallback("UV_CACHE_TAG", "")) {
        (void)env;
    }
    auto base = choose_base_cache_dir();
    if (!base) return std::nullopt;
    return *base / "uv";
}

std::optional<std::filesystem::path> legacy_user_cache_dir() {
    auto base = choose_native_cache_dir();
    if (!base) return std::nullopt;
    auto dir = *base / "uv";
    if (is_windows()) {
        dir /= "cache";
    }
    return dir;
}

std::optional<std::filesystem::path> user_state_dir() {
    auto base = choose_base_data_dir();
    if (!base) return std::nullopt;
    return *base / "uv";
}

std::optional<std::filesystem::path> legacy_user_state_dir() {
    auto base = choose_native_data_dir();
    if (!base) return std::nullopt;
    auto dir = *base / "uv";
    if (is_windows()) {
        dir /= "data";
    }
    return dir;
}

std::optional<std::filesystem::path> user_data_dir() {
    return user_state_dir();
}

std::optional<std::filesystem::path> user_config_dir() {
    auto base = choose_base_config_dir();
    return base;
}

std::optional<std::filesystem::path> user_uv_config_dir() {
    auto base = choose_base_config_dir();
    if (!base) return std::nullopt;
    return *base / "uv";
}

std::optional<std::filesystem::path> system_config_file() {
    if (is_windows()) {
        if (auto drive = get_env_str("SYSTEMDRIVE")) {
            std::filesystem::path candidate = std::filesystem::path(*drive) / "ProgramData" / "uv" / "uv.toml";
            std::error_code ec;
            if (std::filesystem::is_regular_file(candidate, ec) && !ec) {
                return candidate;
            }
        }
        return std::nullopt;
    }

    if (auto path = locate_system_config_xdg(get_env_str("XDG_CONFIG_DIRS"))) {
        return path;
    }

    std::filesystem::path fallback = "/etc/uv/uv.toml";
    std::error_code ec;
    if (std::filesystem::exists(fallback, ec) && !ec) {
        return fallback;
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> user_executable_directory(std::optional<std::string> override_variable) {
    if (override_variable && !override_variable->empty()) {
        if (auto v = get_env_str(override_variable->c_str())) {
            return std::filesystem::path(*v);
        }
    }
    if (auto xdg_bin = parse_xdg_path(get_env_str("XDG_BIN_HOME"))) {
        return xdg_bin;
    }
    if (auto xdg_data = parse_xdg_path(get_env_str("XDG_DATA_HOME"))) {
        return *xdg_data / "../bin";
    }
    if (auto h = get_env_str("HOME")) {
        return std::filesystem::path(*h) / ".local" / "bin";
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> user_python_dir() {
    if (auto env = statics::get_env_with_yv_fallback(
            std::string(statics::EnvVars::UV_PYTHON_DIR),
            std::string(statics::EnvVars::YV_PYTHON_DIR))) {
        return std::filesystem::path(*env);
    }
    auto base = user_state_dir();
    if (!base) return std::nullopt;
    return *base / "python";
}

std::optional<std::filesystem::path> user_tools_dir() {
    if (auto env = statics::get_env_with_yv_fallback(
            std::string(statics::EnvVars::UV_TOOLS_DIR),
            std::string(statics::EnvVars::YV_TOOLS_DIR))) {
        return std::filesystem::path(*env);
    }
    auto base = user_state_dir();
    if (!base) return std::nullopt;
    return *base / "tools";
}

std::optional<std::filesystem::path> user_credentials_dir() {
    if (auto env = statics::get_env_with_yv_fallback(
            std::string(statics::EnvVars::UV_CREDENTIALS_DIR),
            std::string(statics::EnvVars::YV_CREDENTIALS_DIR))) {
        return std::filesystem::path(*env);
    }
    auto base = user_state_dir();
    if (!base) return std::nullopt;
    return *base / "credentials";
}

std::optional<std::filesystem::path> cached_dir_from_env() {
    if (auto env = statics::get_env_with_yv_fallback(
            std::string(statics::EnvVars::UV_CACHE_DIR),
            std::string(statics::EnvVars::YV_CACHE_DIR))) {
        if (!env->empty()) {
            return std::filesystem::path(*env);
        }
    }
    return user_cache_dir();
}

std::filesystem::path cache() {
    if (auto dir = cached_dir_from_env()) {
        return *dir;
    }
    return home() / ".cache" / "yv";
}

std::filesystem::path config() {
    if (auto env = statics::get_env_with_yv_fallback(
            std::string(statics::EnvVars::UV_CONFIG_FILE),
            std::string(statics::EnvVars::YV_CONFIG_FILE))) {
        (void)env;
    }
    if (auto dir = user_uv_config_dir()) {
        return *dir;
    }
    return home() / ".config" / "yv";
}

} // namespace yv::dirs
