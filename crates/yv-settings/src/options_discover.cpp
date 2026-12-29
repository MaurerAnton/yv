// yv-settings/src/options_discover.cpp: загрузка и иерархический поиск конфигурационных файлов
// (uv.toml / yv.toml, pyproject.toml [tool.uv]/[tool.yv], пользовательский и системный конфиги).

#include "yv/dirs.hpp"
#include "yv/settings/options.hpp"
#include "yv/settings/parse.hpp"
#include "yv/static.hpp"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace yv::settings {

namespace {

namespace fs = std::filesystem;

/// Прочитать и разобрать файл `uv.toml` / `yv.toml`; возвращает std::nullopt, если файл отсутствует.
std::optional<FilesystemOptions> try_load_uv_toml(const fs::path& path, std::string_view origin) {
    auto content = detail::try_read_file(path);
    if (!content.has_value()) {
        return std::nullopt;
    }
    try {
        auto tbl = detail::parse_toml_or_throw(*content, path.string());
        Options opts = detail::parse_uv_toml_table(tbl, path.string());
        opts.origin = std::string(origin);
        opts.origin_path = path;
        return FilesystemOptions(std::move(opts), path.parent_path());
    } catch (const std::exception& e) {
        throw std::runtime_error("Failed to parse `" + path.string() + "`: " + e.what());
    }
}

/// Проверить, является ли имя файла `pyproject.toml`.
bool is_pyproject_filename(const fs::path& path) {
    return path.filename() == "pyproject.toml";
}

/// Прочитать значение флага no-system-config из окружения (`UV_NO_SYSTEM_CONFIG` / `YV_NO_SYSTEM_CONFIG`).
bool no_system_config_from_env() {
    auto raw = yv::statics::get_env_with_yv_fallback(
        yv::statics::EnvVars::UV_NO_SYSTEM_CONFIG, "YV_NO_SYSTEM_CONFIG");
    if (!raw.has_value()) return false;
    std::string lower = *raw;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return lower == "1" || lower == "true" || lower == "yes" || lower == "on" || lower == "y" || lower == "t";
}

/// Прочитать значение флага no-config из окружения (`UV_NO_CONFIG` / `YV_NO_CONFIG`).
bool no_config_from_env() {
    auto raw = yv::statics::get_env_with_yv_fallback(
        yv::statics::EnvVars::UV_NO_CONFIG, "YV_NO_CONFIG");
    if (!raw.has_value()) return false;
    std::string lower = *raw;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return lower == "1" || lower == "true" || lower == "yes" || lower == "on" || lower == "y" || lower == "t";
}

} // namespace

// ============================================================================
// FilesystemOptions
// ============================================================================

FilesystemOptions::FilesystemOptions(Options opts, fs::path root)
    : options(std::move(opts)), root_dir(std::move(root)) {}

Options FilesystemOptions::parse_toml_string(std::string_view content,
                                             std::string_view origin_name) {
    auto tbl = detail::parse_toml_or_throw(content, origin_name);
    return detail::parse_uv_toml_table(tbl, origin_name);
}

std::optional<Options> FilesystemOptions::parse_pyproject_string(std::string_view content) {
    auto tbl = detail::parse_toml_or_throw(content, "pyproject.toml");
    return detail::parse_pyproject_table(tbl);
}

FilesystemOptions FilesystemOptions::from_toml_file(const fs::path& path) {
    auto content = detail::try_read_file(path);
    if (!content.has_value()) {
        throw std::runtime_error("Failed to read configuration file `" + path.string() + "`: file not found");
    }
    Options opts = parse_toml_string(*content, path.string());
    opts.origin = "project";
    opts.origin_path = path;
    return FilesystemOptions(std::move(opts), path.parent_path());
}

FilesystemOptions FilesystemOptions::from_pyproject_toml(const fs::path& path) {
    auto content = detail::try_read_file(path);
    if (!content.has_value()) {
        throw std::runtime_error("Failed to read `" + path.string() + "`: file not found");
    }
    auto tbl = detail::parse_toml_or_throw(*content, path.string());
    auto parsed = detail::parse_pyproject_table(tbl);
    if (!parsed.has_value()) {
        Options empty;
        empty.origin = "pyproject.toml";
        empty.origin_path = path;
        return FilesystemOptions(std::move(empty), path.parent_path());
    }
    parsed->origin = "project";
    parsed->origin_path = path;
    return FilesystemOptions(std::move(*parsed), path.parent_path());
}

std::optional<FilesystemOptions> FilesystemOptions::user() {
    // Ищем в пользовательском каталоге конфигурации: $XDG_CONFIG_HOME/uv/uv.toml или yv.toml.
    auto uv_dir = yv::dirs::user_uv_config_dir();
    if (uv_dir.has_value()) {
        if (auto loaded = try_load_uv_toml(*uv_dir / "uv.toml", "user"); loaded.has_value()) {
            return loaded;
        }
        if (auto loaded = try_load_uv_toml(*uv_dir / "yv.toml", "user"); loaded.has_value()) {
            return loaded;
        }
    }
    // Проверяем также базовый пользовательский каталог конфигурации (~/.config/uv/uv.toml).
    auto cfg_dir = yv::dirs::user_config_dir();
    if (cfg_dir.has_value()) {
        if (auto loaded = try_load_uv_toml(*cfg_dir / "uv" / "uv.toml", "user"); loaded.has_value()) {
            return loaded;
        }
        if (auto loaded = try_load_uv_toml(*cfg_dir / "uv" / "yv.toml", "user"); loaded.has_value()) {
            return loaded;
        }
    }
    return std::nullopt;
}

std::optional<FilesystemOptions> FilesystemOptions::system(bool no_system_config) {
    if (no_system_config) {
        return std::nullopt;
    }
    // Проверяем системный конфиг через yv-dirs (/etc/uv/uv.toml) и стандартный путь /etc/uv/yv.toml.
    if (auto sys_file = yv::dirs::system_config_file(); sys_file.has_value()) {
        if (auto loaded = try_load_uv_toml(*sys_file, "system"); loaded.has_value()) {
            return loaded;
        }
    }
    const fs::path default_uv = "/etc/uv/uv.toml";
    if (auto loaded = try_load_uv_toml(default_uv, "system"); loaded.has_value()) {
        return loaded;
    }
    const fs::path default_yv = "/etc/uv/yv.toml";
    if (auto loaded = try_load_uv_toml(default_yv, "system"); loaded.has_value()) {
        return loaded;
    }
    return std::nullopt;
}

std::optional<FilesystemOptions> FilesystemOptions::from_directory(const fs::path& dir) {
    std::vector<std::string> warnings;

    // 1. Приоритетно ищем uv.toml или yv.toml в текущем каталоге.
    const fs::path uv_toml = dir / "uv.toml";
    const fs::path yv_toml = dir / "yv.toml";
    if (auto loaded = try_load_uv_toml(uv_toml, "project"); loaded.has_value()) {
        // Если рядом есть pyproject.toml с [tool.uv]/[tool.yv], фиксируем предупреждение о маскировании.
        detail::collect_masked_fields_warnings(dir, &loaded->options.unknown_keys);
        loaded->options = loaded->options.relative_to(dir);
        return loaded;
    }
    if (auto loaded = try_load_uv_toml(yv_toml, "project"); loaded.has_value()) {
        detail::collect_masked_fields_warnings(dir, &loaded->options.unknown_keys);
        loaded->options = loaded->options.relative_to(dir);
        return loaded;
    }

    // 2. Если uv.toml/yv.toml нет — читаем pyproject.toml (секция [tool.uv] / [tool.yv]).
    const fs::path pyproject = dir / "pyproject.toml";
    auto content = detail::try_read_file(pyproject);
    if (!content.has_value()) {
        return std::nullopt;
    }
    auto tbl = detail::parse_toml_or_throw(*content, pyproject.string());
    auto parsed = detail::parse_pyproject_table(tbl);
    if (!parsed.has_value()) {
        // pyproject.toml без [tool.uv]/[tool.yv] — пропускаем каталог.
        return std::nullopt;
    }
    parsed->origin = "project";
    parsed->origin_path = pyproject;
    *parsed = parsed->relative_to(dir);
    return FilesystemOptions(std::move(*parsed), dir);
}

std::optional<FilesystemOptions> FilesystemOptions::find(const fs::path& start_dir) {
    std::error_code ec;
    fs::path current = start_dir.empty() ? fs::current_path(ec) : start_dir;
    if (ec) return std::nullopt;
    current = current.lexically_normal();

    while (true) {
        try {
            if (auto found = from_directory(current); found.has_value()) {
                return found;
            }
        } catch (const std::exception&) {
            // Если pyproject.toml невалиден, предупреждаем и продолжаем подъём по дереву.
            if (detail::try_read_file(current / "uv.toml").has_value() ||
                detail::try_read_file(current / "yv.toml").has_value()) {
                throw;
            }
            // Невалидный pyproject.toml: продолжаем искать выше по дереву.
        }
        const fs::path parent = current.parent_path();
        if (parent == current || parent.empty()) {
            break;
        }
        current = parent;
    }
    return std::nullopt;
}

std::optional<FilesystemOptions> FilesystemOptions::discover(
    const fs::path& project_dir,
    std::optional<fs::path> explicit_config_file,
    bool no_config,
    bool no_system_config) {
    // Если передан флаг отключения конфигурации (из аргумента или окружения) — ничего не загружаем.
    if (no_config || no_config_from_env()) {
        return std::nullopt;
    }
    if (!no_system_config && no_system_config_from_env()) {
        no_system_config = true;
    }

    // Явный конфигурационный файл (CLI --config-file) либо UV_CONFIG_FILE / YV_CONFIG_FILE.
    std::optional<fs::path> config_path = explicit_config_file;
    if (!config_path.has_value()) {
        if (auto env_cfg = yv::statics::get_env_with_yv_fallback(
                yv::statics::EnvVars::UV_CONFIG_FILE, "YV_CONFIG_FILE");
            env_cfg.has_value() && !env_cfg->empty()) {
            config_path = fs::path(*env_cfg);
        }
    }

    if (config_path.has_value()) {
        // Явный файл имеет наивысший приоритет среди файловых конфигураций.
        if (is_pyproject_filename(*config_path)) {
            return from_pyproject_toml(*config_path);
        }
        return from_toml_file(*config_path);
    }

    // Иерархическое обнаружение: project > user > system.
    std::optional<FilesystemOptions> project_cfg;
    if (!project_dir.empty()) {
        project_cfg = find(project_dir);
    }
    std::optional<FilesystemOptions> user_cfg = user();
    std::optional<FilesystemOptions> system_cfg = system(no_system_config);

    if (project_cfg.has_value() && user_cfg.has_value()) {
        Options merged = project_cfg->options.combine(user_cfg->options);
        return FilesystemOptions(std::move(merged), project_cfg->root_dir);
    }
    if (project_cfg.has_value() && system_cfg.has_value()) {
        Options merged = project_cfg->options.combine(system_cfg->options);
        return FilesystemOptions(std::move(merged), project_cfg->root_dir);
    }
    if (project_cfg.has_value()) {
        return project_cfg;
    }
    if (user_cfg.has_value() && system_cfg.has_value()) {
        Options merged = user_cfg->options.combine(system_cfg->options);
        return FilesystemOptions(std::move(merged), user_cfg->root_dir);
    }
    if (user_cfg.has_value()) {
        return user_cfg;
    }
    return system_cfg;
}

} // namespace yv::settings
