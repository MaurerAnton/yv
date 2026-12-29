#pragma once

#include "yv/cli/commands.hpp"
#include <CLI/CLI.hpp>

#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifdef __unix__
extern char** environ;
#endif

namespace yv::cli::detail {

// Поиск переменной окружения в списке строк формата "KEY=VALUE".
// Поддерживает префиксы UV_ и YV_ (YV_ имеет приоритет, если задан явно).
inline std::optional<std::string> get_env(const std::vector<std::string>& env,
                                          std::string_view uv_key,
                                          std::string_view yv_key) {
    std::optional<std::string> yv_val;
    std::optional<std::string> uv_val;
    for (const auto& entry : env) {
        const auto eq = entry.find('=');
        if (eq == std::string::npos) continue;
        const std::string_view key(entry.data(), eq);
        const std::string val = entry.substr(eq + 1);
        if (key == yv_key) {
            yv_val = val;
        } else if (key == uv_key) {
            uv_val = val;
        }
    }
    return yv_val.has_value() ? yv_val : uv_val;
}

// Разбор булевых значений окружения (1/true/yes/on vs 0/false/no/off).
inline bool parse_env_bool(std::string_view val) {
    return val == "1" || val == "true" || val == "TRUE" || val == "True" ||
           val == "yes" || val == "YES" || val == "on";
}

// Собрать переменные окружения процесса, начинающиеся с UV_ или YV_.
inline std::vector<std::string> collect_process_env() {
    std::vector<std::string> out;
#ifdef __unix__
    if (environ != nullptr) {
        for (char** p = environ; *p != nullptr; ++p) {
            std::string_view entry(*p);
            if (entry.starts_with("UV_") || entry.starts_with("YV_")) {
                out.emplace_back(entry);
            }
        }
    }
#endif
    return out;
}

// Временные буферы для строкового разбора перечислений (совместимость с CLI11 2.x).
struct GlobalBindings {
    int quiet = 0;
    int verbose = 0;
    std::string color;
    std::string python_preference;
    std::string python_downloads;
};

struct IndexBindings {
    std::string index_strategy;
    std::string keyring_provider;
};

struct ResolverBindings {
    std::string resolution;
    std::string prerelease;
    std::string fork_strategy;
    std::string torch_backend;
};

struct InstallerBindings {
    std::string link_mode;
};

// Применить значения по умолчанию из окружения к IndexArgs.
inline void apply_index_env(IndexArgs& idx, const std::vector<std::string>& env) {
    if (auto v = get_env(env, "UV_INDEX", "YV_INDEX")) {
        if (!v->empty()) idx.index = *v;
    }
    if (auto v = get_env(env, "UV_DEFAULT_INDEX", "YV_DEFAULT_INDEX")) {
        if (!v->empty()) idx.default_index = *v;
    }
    if (auto v = get_env(env, "UV_INDEX_URL", "YV_INDEX_URL")) {
        if (!v->empty()) idx.index_url = *v;
    }
    if (auto v = get_env(env, "UV_EXTRA_INDEX_URL", "YV_EXTRA_INDEX_URL")) {
        auto vals = split_comma_list(*v);
        idx.extra_index_url.insert(idx.extra_index_url.end(), vals.begin(), vals.end());
    }
    if (auto v = get_env(env, "UV_FIND_LINKS", "YV_FIND_LINKS")) {
        auto vals = split_comma_list(*v);
        idx.find_links.insert(idx.find_links.end(), vals.begin(), vals.end());
    }
    if (auto v = get_env(env, "UV_NO_INDEX", "YV_NO_INDEX")) {
        idx.no_index = parse_env_bool(*v);
    }
    if (auto v = get_env(env, "UV_INDEX_STRATEGY", "YV_INDEX_STRATEGY")) {
        if (auto parsed = parse_index_strategy(*v)) idx.index_strategy = *parsed;
    }
    if (auto v = get_env(env, "UV_KEYRING_PROVIDER", "YV_KEYRING_PROVIDER")) {
        if (auto parsed = parse_keyring_provider(*v)) idx.keyring_provider = *parsed;
    }
}

// Применить значения по умолчанию из переменных окружения к GlobalArgs.
inline void apply_global_env(GlobalArgs& g, const std::vector<std::string>& env) {
    if (auto v = get_env(env, "UV_NO_CONFIG", "YV_NO_CONFIG")) {
        g.no_config = parse_env_bool(*v);
    }
    if (auto v = get_env(env, "UV_CONFIG_FILE", "YV_CONFIG_FILE")) {
        if (!v->empty()) g.config_file = std::filesystem::path(*v);
    }
    if (auto v = get_env(env, "UV_CACHE_DIR", "YV_CACHE_DIR")) {
        if (!v->empty()) g.cache_dir = std::filesystem::path(*v);
    }
    if (auto v = get_env(env, "UV_NO_CACHE", "YV_NO_CACHE")) {
        g.no_cache = parse_env_bool(*v);
    }
    if (auto v = get_env(env, "UV_OFFLINE", "YV_OFFLINE")) {
        g.offline = parse_env_bool(*v);
    }
    if (auto v = get_env(env, "UV_MANAGED_PYTHON", "YV_MANAGED_PYTHON")) {
        if (parse_env_bool(*v)) {
            g.managed_python = true;
            g.no_managed_python = false;
        }
    }
    if (auto v = get_env(env, "UV_NO_MANAGED_PYTHON", "YV_NO_MANAGED_PYTHON")) {
        if (parse_env_bool(*v)) {
            g.no_managed_python = true;
            g.managed_python = false;
        }
    }
    if (auto v = get_env(env, "UV_PYTHON_PREFERENCE", "YV_PYTHON_PREFERENCE")) {
        if (auto parsed = parse_python_preference(*v)) g.python_preference = parsed;
    }
    if (auto v = get_env(env, "UV_PYTHON_DOWNLOADS", "YV_PYTHON_DOWNLOADS")) {
        if (auto parsed = parse_python_downloads(*v)) g.python_downloads = *parsed;
    }
    if (auto v = get_env(env, "UV_PROJECT", "YV_PROJECT")) {
        if (!v->empty()) g.project = std::filesystem::path(*v);
    }
    if (auto v = get_env(env, "UV_PREVIEW", "YV_PREVIEW")) {
        g.preview = parse_env_bool(*v);
    }
    if (auto v = get_env(env, "UV_PREVIEW_FEATURES", "YV_PREVIEW_FEATURES")) {
        auto features = split_comma_list(*v);
        g.preview_features.insert(g.preview_features.end(), features.begin(), features.end());
    }
    if (auto v = get_env(env, "UV_NATIVE_TLS", "YV_NATIVE_TLS")) {
        g.native_tls = parse_env_bool(*v);
    }
    if (auto v = get_env(env, "UV_INSECURE_HOST", "YV_INSECURE_HOST")) {
        auto hosts = split_comma_list(*v);
        g.allow_insecure_host.insert(g.allow_insecure_host.end(), hosts.begin(), hosts.end());
    }
    if (auto v = get_env(env, "UV_NO_PROGRESS", "YV_NO_PROGRESS")) {
        g.no_progress = parse_env_bool(*v);
    }
    if (auto v = get_env(env, "UV_SHOW_SETTINGS", "YV_SHOW_SETTINGS")) {
        g.show_settings = parse_env_bool(*v);
    }
    apply_index_env(g.index, env);
}

// Регистрация глобальных флагов на конкретной подкоманде CLI11.
inline void add_global_options(CLI::App& app, GlobalArgs& g, GlobalBindings& b) {
    app.add_flag("-q,--quiet", b.quiet, "Use quiet output");
    app.add_flag("-v,--verbose", b.verbose, "Use verbose output");
    app.add_flag("--no-color", g.no_color, "Disable colors");
    app.add_option("--color", b.color, "Control the use of color in output");
    app.add_flag("--no-config", g.no_config, "Avoid discovering configuration files");
    app.add_option("--config-file", g.config_file, "The path to a uv.toml file to use for configuration");
    app.add_option("--cache-dir", g.cache_dir, "Path to the cache directory");
    app.add_flag("--no-cache", g.no_cache, "Avoid reading from or writing to the cache");
    app.add_flag("--offline", g.offline, "Run without accessing the network");
    app.add_flag("--managed-python", g.managed_python, "Require use of uv-managed Python versions");
    app.add_flag("--no-managed-python", g.no_managed_python, "Disable use of uv-managed Python versions");
    app.add_option("--python-preference", b.python_preference, "Whether to prefer managed or system Python versions");
    app.add_option("--python-downloads", b.python_downloads, "Control Python downloads");
    app.add_option("-C,--directory", g.directory, "Change to the given directory prior to running the command");
    app.add_option("--project", g.project, "Run the command within the given project directory");
    app.add_flag("--preview", g.preview, "Whether to enable all unstable preview features");
    app.add_option("--preview-features", g.preview_features, "Include specific unstable preview features");
    app.add_flag("--all-preview-features", g.all_preview_features, "Enable all preview features");
    app.add_flag("--native-tls", g.native_tls, "Whether to load TLS certificates from the native certificate store");
    app.add_option("--allow-insecure-host", g.allow_insecure_host, "Allow insecure connections to a host");
    app.add_flag("--no-progress", g.no_progress, "Hide all progress outputs");
    app.add_flag("--show-settings", g.show_settings, "Show the resolved settings for every setting");
    app.add_flag("--refresh", g.refresh, "Refresh all cached data");
}

// Финализация строковых буферов GlobalBindings в типизированные поля.
inline bool finalize_global_bindings(GlobalArgs& g, const GlobalBindings& b, std::string& error) {
    g.quiet += b.quiet;
    g.verbose += b.verbose;
    if (!b.color.empty()) {
        auto parsed = parse_color_choice(b.color);
        if (!parsed) {
            error = "invalid value '" + b.color + "' for '--color'";
            return false;
        }
        g.color = *parsed;
    }
    if (!b.python_preference.empty()) {
        auto parsed = parse_python_preference(b.python_preference);
        if (!parsed) {
            error = "invalid value '" + b.python_preference + "' for '--python-preference'";
            return false;
        }
        g.python_preference = parsed;
    }
    if (!b.python_downloads.empty()) {
        auto parsed = parse_python_downloads(b.python_downloads);
        if (!parsed) {
            error = "invalid value '" + b.python_downloads + "' for '--python-downloads'";
            return false;
        }
        g.python_downloads = *parsed;
    }
    if (g.no_managed_python) g.managed_python = false;
    if (g.managed_python) g.no_managed_python = false;
    return true;
}

// Регистрация опций индексов на подкоманде CLI11.
inline void add_index_options(CLI::App& app, IndexArgs& idx, IndexBindings& b) {
    app.add_option("--index", idx.index, "A list of URLs to use as package indexes");
    app.add_option("--default-index", idx.default_index, "The URL of the default package index");
    app.add_option("-i,--index-url", idx.index_url, "The URL of the Python Package Index");
    app.add_option("--extra-index-url", idx.extra_index_url, "Extra URLs of package indexes to use");
    app.add_option("-f,--find-links", idx.find_links, "Locations to search for candidate distributions");
    app.add_flag("--no-index", idx.no_index, "Ignore the registry index");
    app.add_option("--index-strategy", b.index_strategy, "The strategy to use when resolving against multiple index URLs");
    app.add_option("--keyring-provider", b.keyring_provider, "Attempt to use `keyring` for authentication");
}

inline bool finalize_index_bindings(IndexArgs& idx, const IndexBindings& b, std::string& error) {
    if (!b.index_strategy.empty()) {
        auto parsed = parse_index_strategy(b.index_strategy);
        if (!parsed) {
            error = "invalid value '" + b.index_strategy + "' for '--index-strategy'";
            return false;
        }
        idx.index_strategy = *parsed;
    }
    if (!b.keyring_provider.empty()) {
        auto parsed = parse_keyring_provider(b.keyring_provider);
        if (!parsed) {
            error = "invalid value '" + b.keyring_provider + "' for '--keyring-provider'";
            return false;
        }
        idx.keyring_provider = *parsed;
    }
    return true;
}

// Регистрация опций резолвера на подкоманде CLI11.
inline void add_resolver_options(CLI::App& app, ResolverArgs& r, ResolverBindings& b) {
    app.add_flag("-U,--upgrade", r.upgrade, "Allow package upgrades");
    app.add_option("-P,--upgrade-package", r.upgrade_package, "Allow specific packages to be upgraded");
    app.add_option("--resolution", b.resolution, "The strategy to use when selecting between different versions");
    app.add_option("--prerelease", b.prerelease, "The strategy to use when considering pre-release versions");
    app.add_option("--fork-strategy", b.fork_strategy, "The strategy to use when selecting multiple versions of a given package");
    app.add_option("--exclude-newer", r.exclude_newer, "Limit candidate packages to those published before the given date");
    app.add_flag("--no-sources", r.no_sources, "Ignore the tool.uv.sources table when resolving dependencies");
    app.add_option("-c,--constraint", r.constraints, "Constrain versions using the given constraints file");
    app.add_option("--override", r.overrides, "Override versions using the given override file");
    app.add_option("--exclude", r.excludes, "Exclude packages from the resolution");
    app.add_option("-b,--build-constraint", r.build_constraints, "Constrain build dependencies using the given constraints file");
    app.add_option("--no-binary", r.no_binary, "Don't install pre-built wheels");
    app.add_option("--no-build", r.no_build, "Don't build source distributions");
    app.add_flag("--no-build-isolation", r.no_build_isolation, "Disable isolation when building source distributions");
    app.add_option("--torch-backend", b.torch_backend, "The backend to use when fetching packages in the PyTorch ecosystem");
    app.add_option("--config-setting", r.config_settings, "Settings to pass to the PEP 517 build backend");
}

inline bool finalize_resolver_bindings(ResolverArgs& r, const ResolverBindings& b, std::string& error) {
    if (!b.resolution.empty()) {
        auto parsed = parse_resolution_mode(b.resolution);
        if (!parsed) {
            error = "invalid value '" + b.resolution + "' for '--resolution'";
            return false;
        }
        r.resolution = *parsed;
    }
    if (!b.prerelease.empty()) {
        auto parsed = parse_prerelease_mode(b.prerelease);
        if (!parsed) {
            error = "invalid value '" + b.prerelease + "' for '--prerelease'";
            return false;
        }
        r.prerelease = *parsed;
    }
    if (!b.fork_strategy.empty()) {
        auto parsed = parse_fork_strategy(b.fork_strategy);
        if (!parsed) {
            error = "invalid value '" + b.fork_strategy + "' for '--fork-strategy'";
            return false;
        }
        r.fork_strategy = *parsed;
    }
    if (!b.torch_backend.empty()) {
        auto parsed = parse_torch_mode(b.torch_backend);
        if (!parsed) {
            error = "invalid value '" + b.torch_backend + "' for '--torch-backend'";
            return false;
        }
        r.torch_backend = parsed;
    }
    return true;
}

// Регистрация опций установщика на подкоманде CLI11.
inline void add_installer_options(CLI::App& app, InstallerArgs& inst, InstallerBindings& b) {
    app.add_flag("--reinstall", inst.reinstall, "Reinstall all packages");
    app.add_option("--reinstall-package", inst.reinstall_package, "Reinstall a specific package");
    app.add_option("--link-mode", b.link_mode, "The method to use when installing packages from the global cache");
    app.add_flag("--compile-bytecode", inst.compile_bytecode, "Compile Python files to bytecode after installation");
    app.add_flag("--no-deps", inst.no_deps, "Ignore package dependencies");
    app.add_flag("--strict", inst.strict, "Validate the Python environment after completing the installation");
    app.add_flag("--no-editable", inst.no_editable, "Install any editable dependencies as non-editable");
    app.add_flag("--no-install-project", inst.no_install_project, "Do not install the current project");
    app.add_flag("--no-install-workspace", inst.no_install_workspace, "Do not install any workspace members");
    app.add_flag("--inexact", inst.inexact, "Do not remove extraneous packages present in the environment");
    app.add_flag("--exact", inst.exact, "Perform an exact sync, removing extraneous packages");
}

inline bool finalize_installer_bindings(InstallerArgs& inst, const InstallerBindings& b, std::string& error) {
    if (!b.link_mode.empty()) {
        auto parsed = parse_link_mode(b.link_mode);
        if (!parsed) {
            error = "invalid value '" + b.link_mode + "' for '--link-mode'";
            return false;
        }
        inst.link_mode = *parsed;
    }
    return true;
}

// Разделение списка токенов по первому токену "--".
// Возвращает true, если разделитель "--" был найден.
inline bool split_double_dash(const std::vector<std::string>& tokens,
                              std::vector<std::string>& before,
                              std::vector<std::string>& after) {
    before.clear();
    after.clear();
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (tokens[i] == "--") {
            after.assign(tokens.begin() + static_cast<std::ptrdiff_t>(i + 1), tokens.end());
            return true;
        }
        before.push_back(tokens[i]);
    }
    return false;
}

// Декларации модульных парсеров конкретных групп подкоманд.
CommandVariant parse_project_command(const std::string& cmd,
                                     const std::vector<std::string>& tokens,
                                     GlobalArgs& global,
                                     const std::vector<std::string>& env,
                                     std::string& error,
                                     std::string& subcommand_path);

CommandVariant parse_pip_tool_command(const std::string& cmd,
                                      const std::vector<std::string>& tokens,
                                      GlobalArgs& global,
                                      const std::vector<std::string>& env,
                                      std::string& error,
                                      std::string& subcommand_path);

CommandVariant parse_python_misc_command(const std::string& cmd,
                                         const std::vector<std::string>& tokens,
                                         GlobalArgs& global,
                                         const std::vector<std::string>& env,
                                         std::string& error,
                                         std::string& subcommand_path);

}  // namespace yv::cli::detail
