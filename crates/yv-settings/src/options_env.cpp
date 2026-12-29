// yv-settings/src/options_env.cpp: чтение конфигурации из переменных окружения UV_* и YV_*.
// Приоритет: UV_<NAME> перекрывает YV_<NAME>; пустые значения игнорируются.

#include "yv/settings/options.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace yv::settings {

namespace {

std::optional<std::string> env_string(std::string_view uv_name, std::string_view yv_name) {
    return yv::statics::get_env_with_yv_fallback(uv_name, yv_name);
}

std::string to_lower_ascii(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

std::optional<bool> env_bool(std::string_view uv_name, std::string_view yv_name) {
    auto raw = env_string(uv_name, yv_name);
    if (!raw.has_value()) return std::nullopt;
    const auto lower = to_lower_ascii(*raw);
    if (lower == "y" || lower == "yes" || lower == "t" || lower == "true" || lower == "on" || lower == "1") {
        return true;
    }
    if (lower == "n" || lower == "no" || lower == "f" || lower == "false" || lower == "off" || lower == "0") {
        return false;
    }
    throw yv::statics::InvalidEnvironmentVariable(
        std::string(uv_name), *raw, "expected a boolean value");
}

std::optional<std::uint32_t> env_u32(std::string_view uv_name, std::string_view yv_name) {
    auto raw = env_string(uv_name, yv_name);
    if (!raw.has_value()) return std::nullopt;
    try {
        std::size_t pos = 0;
        const auto val = std::stoull(*raw, &pos, 10);
        if (pos != raw->size()) {
            throw yv::statics::InvalidEnvironmentVariable(
                std::string(uv_name), *raw, "expected an unsigned integer");
        }
        return static_cast<std::uint32_t>(val);
    } catch (const yv::statics::InvalidEnvironmentVariable&) {
        throw;
    } catch (...) {
        throw yv::statics::InvalidEnvironmentVariable(
            std::string(uv_name), *raw, "expected an unsigned integer");
    }
}

/// Разделить строку по пробелам или запятым (семантика `parse_comma_separated` / пробельных списков в uv).
std::vector<std::string> split_env_list(std::string_view raw) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : raw) {
        if (c == ',' || c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            if (!cur.empty()) {
                out.push_back(std::move(cur));
                cur.clear();
            }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) {
        out.push_back(std::move(cur));
    }
    return out;
}

std::optional<std::vector<std::string>> env_string_list(std::string_view uv_name,
                                                        std::string_view yv_name) {
    auto raw = env_string(uv_name, yv_name);
    if (!raw.has_value()) return std::nullopt;
    // В uv переменные списков разделяются пробелами или запятыми; учитываем обе формы.
    return split_env_list(*raw);
}

std::optional<std::vector<yv::PackageName>> env_package_list(std::string_view uv_name,
                                                             std::string_view yv_name) {
    auto items = env_string_list(uv_name, yv_name);
    if (!items.has_value()) return std::nullopt;
    std::vector<yv::PackageName> out;
    out.reserve(items->size());
    for (const auto& item : *items) {
        if (auto pkg = yv::PackageName::try_parse(item); pkg.has_value()) {
            out.push_back(std::move(*pkg));
        }
    }
    return out;
}

std::optional<std::vector<yv::Requirement>> env_requirement_list(std::string_view uv_name,
                                                                 std::string_view yv_name) {
    auto raw = env_string(uv_name, yv_name);
    if (!raw.has_value()) return std::nullopt;
    // В uv требования в UV_OVERRIDE/UV_CONSTRAINT разделяются пробелами (с поддержкой маркеров).
    // Простой разбор по пробелам с объединением скобок маркера `; ...`.
    std::vector<yv::Requirement> out;
    std::vector<std::string> items = split_env_list(*raw);
    for (const auto& item : items) {
        try {
            out.push_back(yv::Requirement::parse(item));
        } catch (...) {
            // Некорректные элементы пропускаются.
        }
    }
    return out;
}

std::optional<std::map<std::string, std::vector<std::string>>> env_config_settings() {
    auto raw = env_string("UV_CONFIG_SETTINGS", "YV_CONFIG_SETTINGS");
    if (!raw.has_value()) return std::nullopt;
    // Формат: package:key=val[,key=val]
    std::map<std::string, std::vector<std::string>> out;
    std::stringstream ss(*raw);
    std::string entry;
    while (std::getline(ss, entry, ',')) {
        auto colon = entry.find(':');
        if (colon == std::string::npos) continue;
        std::string pkg = entry.substr(0, colon);
        std::string kv = entry.substr(colon + 1);
        if (!pkg.empty() && !kv.empty()) {
            (*out)[pkg].push_back(kv);
        }
    }
    return out;
}

std::optional<yv::workspace::Index> parse_index_env(std::string_view raw) {
    if (raw.empty()) return std::nullopt;
    yv::workspace::Index idx;
    // Формат `name=URL` или просто URL.
    auto eq = raw.find('=');
    if (eq != std::string_view::npos) {
        idx.name = std::string(raw.substr(0, eq));
        idx.url = std::string(raw.substr(eq + 1));
    } else {
        idx.url = std::string(raw);
    }
    return idx;
}

} // namespace

Options Options::from_env() {
    Options out;
    out.origin = "env";

    // Ключи источников и индексов
    out.index_url = env_string(yv::statics::EnvVars::UV_INDEX_URL, "YV_INDEX_URL");
    out.extra_index_url = env_string_list(yv::statics::EnvVars::UV_EXTRA_INDEX_URL, "YV_EXTRA_INDEX_URL");
    if (auto raw_idx = env_string(yv::statics::EnvVars::UV_INDEX, "YV_INDEX"); raw_idx.has_value()) {
        std::vector<yv::workspace::Index> idxs;
        for (const auto& item : split_env_list(*raw_idx)) {
            if (auto idx = parse_index_env(item); idx.has_value()) {
                idxs.push_back(std::move(*idx));
            }
        }
        if (!idxs.empty()) out.index = std::move(idxs);
    }
    if (auto raw_def = env_string(yv::statics::EnvVars::UV_DEFAULT_INDEX, "YV_DEFAULT_INDEX");
        raw_def.has_value()) {
        out.default_index = parse_index_env(*raw_def);
    }
    out.find_links = env_string_list(yv::statics::EnvVars::UV_FIND_LINKS, "YV_FIND_LINKS");
    out.no_index = env_bool("UV_NO_INDEX", "YV_NO_INDEX");

    // Индексы, аутентификация и сеть
    out.index_strategy = env_string(yv::statics::EnvVars::UV_INDEX_STRATEGY, "YV_INDEX_STRATEGY");
    out.keyring_provider = env_string(yv::statics::EnvVars::UV_KEYRING_PROVIDER, "YV_KEYRING_PROVIDER");
    out.allow_insecure_host = env_string_list(yv::statics::EnvVars::UV_INSECURE_HOST, "YV_INSECURE_HOST");
    out.native_tls = env_bool("UV_NATIVE_TLS", "YV_NATIVE_TLS");
    out.offline = env_bool(yv::statics::EnvVars::UV_OFFLINE, "YV_OFFLINE");
    out.no_cache = env_bool(yv::statics::EnvVars::UV_NO_CACHE, "YV_NO_CACHE");
    out.cache_dir = env_string(yv::statics::EnvVars::UV_CACHE_DIR, "YV_CACHE_DIR");

    // Preview и Python
    out.preview = env_bool(yv::statics::EnvVars::UV_PREVIEW, "YV_PREVIEW");
    out.python_preference = env_string(yv::statics::EnvVars::UV_PYTHON_PREFERENCE, "YV_PYTHON_PREFERENCE");
    out.python_downloads = env_string(yv::statics::EnvVars::UV_PYTHON_DOWNLOADS, "YV_PYTHON_DOWNLOADS");
    out.managed_python = env_bool(yv::statics::EnvVars::UV_MANAGED_PYTHON, "YV_MANAGED_PYTHON");
    out.no_managed_python = env_bool(yv::statics::EnvVars::UV_NO_MANAGED_PYTHON, "YV_NO_MANAGED_PYTHON");
    out.python_install_mirror = env_string(yv::statics::EnvVars::UV_PYTHON_INSTALL_MIRROR, "YV_PYTHON_INSTALL_MIRROR");
    out.pypy_install_mirror = env_string(yv::statics::EnvVars::UV_PYPY_INSTALL_MIRROR, "YV_PYPY_INSTALL_MIRROR");

    // Резолвинг
    out.resolution = env_string(yv::statics::EnvVars::UV_RESOLUTION, "YV_RESOLUTION");
    out.prerelease = env_string(yv::statics::EnvVars::UV_PRERELEASE, "YV_PRERELEASE");
    out.fork_strategy = env_string(yv::statics::EnvVars::UV_FORK_STRATEGY, "YV_FORK_STRATEGY");
    out.exclude_newer = env_string(yv::statics::EnvVars::UV_EXCLUDE_NEWER, "YV_EXCLUDE_NEWER");
    out.override_dependencies = env_requirement_list(yv::statics::EnvVars::UV_OVERRIDE, "YV_OVERRIDE");
    out.constraint_dependencies = env_requirement_list(yv::statics::EnvVars::UV_CONSTRAINT, "YV_CONSTRAINT");
    out.exclude_dependencies = env_package_list(yv::statics::EnvVars::UV_EXCLUDE, "YV_EXCLUDE");
    out.environments = env_string_list("UV_ENVIRONMENTS", "YV_ENVIRONMENTS");
    out.required_environments = env_string_list("UV_REQUIRED_ENVIRONMENTS", "YV_REQUIRED_ENVIRONMENTS");
    out.default_groups = env_string_list("UV_DEFAULT_GROUPS", "YV_DEFAULT_GROUPS");
    out.no_sources = env_bool(yv::statics::EnvVars::UV_NO_SOURCES, "YV_NO_SOURCES");

    // Сборка и установка
    out.link_mode = env_string(yv::statics::EnvVars::UV_LINK_MODE, "YV_LINK_MODE");
    out.compile_bytecode = env_bool(yv::statics::EnvVars::UV_COMPILE_BYTECODE, "YV_COMPILE_BYTECODE");
    out.no_binary = env_package_list(yv::statics::EnvVars::UV_NO_BINARY, "YV_NO_BINARY");
    out.no_build = env_package_list(yv::statics::EnvVars::UV_NO_BUILD, "YV_NO_BUILD");
    out.no_build_isolation = env_bool(yv::statics::EnvVars::UV_NO_BUILD_ISOLATION, "YV_NO_BUILD_ISOLATION");
    out.no_build_isolation_package = env_package_list("UV_NO_BUILD_ISOLATION_PACKAGE", "YV_NO_BUILD_ISOLATION_PACKAGE");
    out.reinstall = env_bool("UV_REINSTALL", "YV_REINSTALL");
    out.upgrade = env_bool("UV_UPGRADE", "YV_UPGRADE");
    out.config_settings = env_config_settings();

    // Параллелизм
    out.concurrent_downloads = env_u32(yv::statics::EnvVars::UV_CONCURRENT_DOWNLOADS, "YV_CONCURRENT_DOWNLOADS");
    out.concurrent_builds = env_u32(yv::statics::EnvVars::UV_CONCURRENT_BUILDS, "YV_CONCURRENT_BUILDS");
    out.concurrent_installs = env_u32(yv::statics::EnvVars::UV_CONCURRENT_INSTALLS, "YV_CONCURRENT_INSTALLS");

    // Публикация
    out.publish_url = env_string(yv::statics::EnvVars::UV_PUBLISH_URL, "YV_PUBLISH_URL");
    out.check_url = env_string(yv::statics::EnvVars::UV_PUBLISH_CHECK_URL, "YV_PUBLISH_CHECK_URL");

    // Прочие ключи
    out.torch_backend = env_string(yv::statics::EnvVars::UV_TORCH_BACKEND, "YV_TORCH_BACKEND");
    out.required_version = env_string("UV_REQUIRED_VERSION", "YV_REQUIRED_VERSION");
    out.no_config = env_bool(yv::statics::EnvVars::UV_NO_CONFIG, "YV_NO_CONFIG");
    out.no_system_config = env_bool(yv::statics::EnvVars::UV_NO_SYSTEM_CONFIG, "YV_NO_SYSTEM_CONFIG");

    return out;
}

Options Options::from_env_pip() {
    Options out;
    out.origin = "env:pip";
    PipOptions pip;

    pip.index_url = env_string("UV_PIP_INDEX_URL", "YV_PIP_INDEX_URL");
    pip.extra_index_url = env_string_list("UV_PIP_EXTRA_INDEX_URL", "YV_PIP_EXTRA_INDEX_URL");
    pip.find_links = env_string_list("UV_PIP_FIND_LINKS", "YV_PIP_FIND_LINKS");
    pip.no_index = env_bool("UV_PIP_NO_INDEX", "YV_PIP_NO_INDEX");
    pip.index_strategy = env_string("UV_PIP_INDEX_STRATEGY", "YV_PIP_INDEX_STRATEGY");
    pip.keyring_provider = env_string("UV_PIP_KEYRING_PROVIDER", "YV_PIP_KEYRING_PROVIDER");
    pip.allow_insecure_host = env_string_list("UV_PIP_INSECURE_HOST", "YV_PIP_INSECURE_HOST");
    pip.native_tls = env_bool("UV_PIP_NATIVE_TLS", "YV_PIP_NATIVE_TLS");
    pip.offline = env_bool("UV_PIP_OFFLINE", "YV_PIP_OFFLINE");
    pip.no_cache = env_bool("UV_PIP_NO_CACHE", "YV_PIP_NO_CACHE");
    pip.cache_dir = env_string("UV_PIP_CACHE_DIR", "YV_PIP_CACHE_DIR");
    pip.preview = env_bool("UV_PIP_PREVIEW", "YV_PIP_PREVIEW");
    pip.python_preference = env_string("UV_PIP_PYTHON_PREFERENCE", "YV_PIP_PYTHON_PREFERENCE");
    pip.python_downloads = env_string("UV_PIP_PYTHON_DOWNLOADS", "YV_PIP_PYTHON_DOWNLOADS");
    pip.managed_python = env_bool("UV_PIP_MANAGED_PYTHON", "YV_PIP_MANAGED_PYTHON");
    pip.no_managed_python = env_bool("UV_PIP_NO_MANAGED_PYTHON", "YV_PIP_NO_MANAGED_PYTHON");
    pip.system = env_bool(yv::statics::EnvVars::UV_PIP_SYSTEM_PYTHON, "YV_PIP_SYSTEM_PYTHON");
    pip.break_system_packages = env_bool("UV_PIP_BREAK_SYSTEM_PACKAGES", "YV_PIP_BREAK_SYSTEM_PACKAGES");
    pip.resolution = env_string("UV_PIP_RESOLUTION", "YV_PIP_RESOLUTION");
    pip.prerelease = env_string("UV_PIP_PRERELEASE", "YV_PIP_PRERELEASE");
    pip.fork_strategy = env_string("UV_PIP_FORK_STRATEGY", "YV_PIP_FORK_STRATEGY");
    pip.exclude_newer = env_string("UV_PIP_EXCLUDE_NEWER", "YV_PIP_EXCLUDE_NEWER");
    pip.link_mode = env_string("UV_PIP_LINK_MODE", "YV_PIP_LINK_MODE");
    pip.compile_bytecode = env_bool("UV_PIP_COMPILE_BYTECODE", "YV_PIP_COMPILE_BYTECODE");
    pip.no_binary = env_package_list("UV_PIP_NO_BINARY", "YV_PIP_NO_BINARY");
    pip.no_build = env_package_list("UV_PIP_NO_BUILD", "YV_PIP_NO_BUILD");
    pip.no_build_isolation = env_bool("UV_PIP_NO_BUILD_ISOLATION", "YV_PIP_NO_BUILD_ISOLATION");
    pip.no_build_isolation_package = env_package_list("UV_PIP_NO_BUILD_ISOLATION_PACKAGE", "YV_PIP_NO_BUILD_ISOLATION_PACKAGE");
    pip.reinstall = env_bool("UV_PIP_REINSTALL", "YV_PIP_REINSTALL");
    pip.upgrade = env_bool("UV_PIP_UPGRADE", "YV_PIP_UPGRADE");
    pip.concurrent_downloads = env_u32("UV_PIP_CONCURRENT_DOWNLOADS", "YV_PIP_CONCURRENT_DOWNLOADS");
    pip.concurrent_builds = env_u32("UV_PIP_CONCURRENT_BUILDS", "YV_PIP_CONCURRENT_BUILDS");
    pip.concurrent_installs = env_u32("UV_PIP_CONCURRENT_INSTALLS", "YV_PIP_CONCURRENT_INSTALLS");
    pip.publish_url = env_string("UV_PIP_PUBLISH_URL", "YV_PIP_PUBLISH_URL");
    pip.check_url = env_string("UV_PIP_CHECK_URL", "YV_PIP_CHECK_URL");
    pip.torch_backend = env_string("UV_PIP_TORCH_BACKEND", "YV_PIP_TORCH_BACKEND");
    pip.required_version = env_string("UV_PIP_REQUIRED_VERSION", "YV_PIP_REQUIRED_VERSION");
    pip.override_dependencies = env_requirement_list("UV_PIP_OVERRIDE", "YV_PIP_OVERRIDE");
    pip.constraint_dependencies = env_requirement_list("UV_PIP_CONSTRAINT", "YV_PIP_CONSTRAINT");

    out.pip = std::move(pip);
    return out;
}

} // namespace yv::settings
