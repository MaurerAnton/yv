#pragma once

// yv-build-backend: настройки бэкенда сборки ([tool.uv.build-backend] / [tool.yv.build-backend])
// Порт uv-build-backend::settings

#include "yv/globfilter.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv::build_backend {

// ============================================================================
// BuildBackendError
// ============================================================================

/// Ошибка бэкенда сборки yv-build-backend (паритет со StreamableBuildBackendError).
struct BuildBackendError : public std::runtime_error {
    enum class Kind : uint8_t {
        IoError,
        InvalidPyprojectToml,
        InvalidProjectMetadata,
        InvalidSettings,
        InvalidModule,
        InvalidGlob,
        InvalidWheel,
        InvalidSdist,
        ZipError,
        TarError,
        MissingFile,
        DynamicFieldUnsupported,
        InvalidMetadata,
        InvalidVersion,
        InvalidRequirement,
    };

    Kind kind{Kind::IoError};
    std::string detail;

    BuildBackendError(Kind k, const std::string& msg, std::string det = {})
        : std::runtime_error(msg), kind(k), detail(std::move(det)) {}
};

// ============================================================================
// DataScheme: каталоги стандартной схемы данных wheel (PEP 427)
// ============================================================================

/// Канонические подкаталоги схемы данных wheel (PEP 427).
enum class DataScheme : uint8_t {
    Purelib,
    Platlib,
    Headers,
    Scripts,
    Data,
};

/// Строковое имя схемы данных (`purelib`, `platlib`, `headers`, `scripts`, `data`).
std::string_view data_scheme_name(DataScheme scheme);

/// Разбор имени схемы данных.
std::optional<DataScheme> parse_data_scheme(std::string_view name);

// ============================================================================
// BuildBackendSettings
// ============================================================================

/// Настройки бэкенда сборки из таблицы `[tool.uv.build-backend]` / `[tool.yv.build-backend]`.
struct BuildBackendSettings {
    /// Явное переопределение имени модуля/пакета (`module-name`).
    std::optional<std::string> module_name;

    /// Корневой каталог модуля (`module-root`), например `src` или `.`.
    /// Если не задан, автоматически выбирается `src` (при наличии) либо `.`.
    std::optional<std::string> module_root;

    /// Правила включения исходников в wheel и sdist (`source-include`).
    std::vector<yv::globfilter::PortableGlob> source_include;

    /// Правила исключения исходников (`source-exclude`).
    std::vector<yv::globfilter::PortableGlob> source_exclude;

    /// Дополнительные правила исключения из wheel (`wheel-exclude`).
    std::vector<yv::globfilter::PortableGlob> wheel_exclude;

    /// Применять ли встроенные исключения (`__pycache__`, `.git`, `.venv`, ...).
    bool default_excludes{true};

    /// Поддержка namespace-пакетов (PEP 420).
    bool namespace_pkg{true};

    /// Каталоги данных схемы (например, `scripts = "my_scripts"`).
    std::map<DataScheme, std::string> data_dirs;

    /// Каталог предсобранных данных (`built-data`), включаемый в корень wheel.
    std::optional<std::string> built_data;

    /// Правила включения файлов в sdist (`source-distribution-include`).
    std::vector<yv::globfilter::PortableGlob> sdist_include;

    /// Правила исключения файлов из sdist (`source-distribution-exclude`).
    std::vector<yv::globfilter::PortableGlob> sdist_exclude;

    /// Не включать ли README/LICENSE автоматически (поле оставлено для паритета).
    bool include_root_files{true};

    /// Разобрать настройки из содержимого `pyproject.toml`.
    /// Поддерживает секции `[tool.uv.build-backend]` и `[tool.yv.build-backend]`.
    static BuildBackendSettings from_pyproject_toml(std::string_view content);

    /// Прочитать `pyproject.toml` из каталога проекта и разобрать настройки.
    static BuildBackendSettings from_source_tree(const std::filesystem::path& source_tree);

    /// Определить фактический `module_root` относительно `source_tree`.
    /// Если `module_root` не задан и существует `<source_tree>/src` (каталог),
    /// возвращается `source_tree / "src"`, иначе `source_tree`.
    std::filesystem::path resolve_module_root(const std::filesystem::path& source_tree) const;

    /// Проверить, исключён ли относительный путь (относительно корня проекта)
    /// встроенными исключениями (при `default_excludes == true`).
    bool is_default_excluded(const std::filesystem::path& relative_path, bool is_dir = false) const;

    /// Проверить, должен ли путь (относительно корня проекта) попасть в wheel.
    bool should_include_in_wheel(const std::filesystem::path& relative_path,
                                 bool is_dir = false) const;

    /// Проверить, должен ли путь (относительно корня проекта) попасть в sdist.
    bool should_include_in_sdist(const std::filesystem::path& relative_path,
                                 bool is_dir = false) const;
};

/// Встроенные паттерны исключений по умолчанию (в формате PortableGlob Peb639).
const std::vector<std::string>& default_exclude_patterns();

} // namespace yv::build_backend
