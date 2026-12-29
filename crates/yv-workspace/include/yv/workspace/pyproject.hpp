#pragma once

// yv-workspace: разбор pyproject.toml (PEP 621, PEP 517, PEP 735, [tool.uv] / [tool.yv])
// Порт uv-workspace::pyproject::{PyProjectToml, Project, Tool, ToolUv}

#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/pypi_types/conflicts.hpp"
#include "yv/workspace/sources.hpp"

#include <toml.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv::workspace {

// ============================================================================
// ProjectName: валидированное имя проекта PEP 621
// ============================================================================

/// Валидированное имя проекта PEP 621 (нормализуется по PEP 503, различает raw/normalized).
class ProjectName {
public:
    ProjectName() = default;
    explicit ProjectName(std::string raw, std::string normalized)
        : raw_(std::move(raw)), normalized_(std::move(normalized)) {}

    static ProjectName parse(std::string_view raw);
    static std::optional<ProjectName> try_parse(std::string_view raw) noexcept;

    const std::string& raw() const noexcept { return raw_; }
    const std::string& as_str() const noexcept { return raw_; }
    const std::string& normalized() const noexcept { return normalized_; }
    PackageName as_package_name() const { return PackageName::parse(raw_); }
    bool empty() const noexcept { return raw_.empty(); }

    /// Проверить, является ли нормализованное имя зарезервированным инструментом.
    bool is_reserved() const;
    bool is_valid_project_name() const;

    auto operator<=>(const ProjectName& o) const noexcept {
        return normalized_ <=> o.normalized_;
    }
    bool operator==(const ProjectName& o) const noexcept {
        return normalized_ == o.normalized_;
    }

private:
    std::string raw_;
    std::string normalized_;
};

// ============================================================================
// PyprojectTomlError
// ============================================================================

/// Ошибка разбора `pyproject.toml` (паритет с `PyprojectTomlError`).
class PyprojectTomlError : public std::runtime_error {
public:
    enum class Kind : uint8_t {
        Toml,
        Source,
        MissingName,
        MissingVersion,
        InvalidProjectName,
        Io,
    };

    Kind kind{Kind::Toml};
    std::string path;

    PyprojectTomlError(Kind k, std::string msg, std::string file_path = {})
        : std::runtime_error(std::move(msg))
        , kind(k)
        , path(std::move(file_path)) {}
};

// ============================================================================
// Метаданные PEP 621: Person, License, Readme, ProjectMetadata
// ============================================================================

/// Автор или сопровождающий пакета (`authors` / `maintainers`).
struct Person {
    std::string name;
    std::optional<std::string> email;

    bool operator==(const Person&) const = default;
};

/// Лицензия проекта: текст, файл или валидированный SPDX-идентификатор.
struct License {
    enum class Kind : uint8_t {
        Text,
        File,
        Spdx,
    };

    Kind kind{Kind::Text};
    std::string value;

    /// Проверить допустимость строки SPDX-выражения (упрощённая синтаксическая проверка).
    static bool is_valid_spdx(std::string_view expr);

    bool operator==(const License&) const = default;
};

/// Описание readme проекта (строка или таблица `{file = "...", content-type = "..."}`).
struct Readme {
    std::string path;
    std::optional<std::string> content_type;
    std::optional<std::string> charset;

    bool operator==(const Readme&) const = default;
};

/// Метаданные таблицы `[project]` по PEP 621.
struct ProjectMetadata {
    ProjectName name;
    std::optional<std::string> version;
    std::optional<std::string> description;
    std::optional<Readme> readme;
    std::optional<std::string> requires_python;
    std::optional<License> license;
    std::vector<Person> authors;
    std::vector<Person> maintainers;
    std::vector<std::string> keywords;
    std::vector<std::string> classifiers;
    std::map<std::string, std::string> urls;
    std::map<std::string, std::string> scripts;
    std::map<std::string, std::string> gui_scripts;
    std::map<std::pair<std::string, std::string>, std::string> entry_points;
    std::vector<std::string> dependencies;
    std::map<ExtraName, std::vector<std::string>> optional_dependencies;
    std::vector<std::string> dynamic;

    /// Проверить, объявлено ли поле в списке `dynamic`.
    bool is_dynamic(std::string_view field) const;

    /// Получить разобранный спецификатор `requires-python`.
    std::optional<VersionSpecifiers> parsed_requires_python() const;

    /// Разобрать таблицу `[project]`.
    static ProjectMetadata from_toml_table(const ::toml::value& table,
                                           const std::string& file_path = {},
                                           bool allow_missing_version = false);
};

// ============================================================================
// PyProjectToml: полный разбор pyproject.toml
// ============================================================================

/// Разобранный документ `pyproject.toml` (паритет с `uv_workspace::pyproject::PyProjectToml`).
struct PyProjectToml {
    std::optional<ProjectMetadata> project;
    std::optional<BuildSystem> build_system;
    std::optional<yv::pypi::DependencyGroups> dependency_groups;
    std::optional<ToolUv> tool_uv;
    std::string raw_text;

    /// Разобрать из строки TOML (бросает `PyprojectTomlError`).
    static PyProjectToml from_toml_str(std::string_view raw,
                                       std::string_view path = "pyproject.toml");

    /// Разобрать из файла `pyproject.toml` (бросает `PyprojectTomlError`).
    static PyProjectToml from_path(const std::filesystem::path& path);

    /// Попытаться прочитать из файла (возвращает `nullopt` при отсутствии файла).
    static std::optional<PyProjectToml> try_from_path(const std::filesystem::path& path);

    /// Возвращает `true`, если манифест явно объявляет корень воркспейса (`[tool.uv.workspace]`).
    bool is_workspace_root() const noexcept;

    /// Явно заданные `default-groups` (без валидации имён).
    std::optional<DefaultGroups> configured_default_groups() const;

    /// Валидированные группы по умолчанию (по умолчанию `["dev"]`).
    DefaultGroups default_groups() const;

    /// Явная настройка `tool.uv.package` (если задана).
    std::optional<bool> tool_uv_package() const;

    /// Считать ли проект устанавливаемым Python-пакетом (а не виртуальным).
    bool is_package(bool require_build_system = true) const;

    /// Возвращает `true`, если в `[project]` определены `scripts`, `gui-scripts` или `entry-points`.
    bool has_scripts() const noexcept;

    /// Возвращает `true`, если проект не помечен как `managed = false`.
    bool is_managed() const noexcept;

    /// Конфигурация `[tool.uv.workspace]`, если задана.
    const std::optional<WorkspaceConfig>& workspace_config() const noexcept;

    /// Спецификатор `requires-python` из `[project]`, если задан.
    std::optional<std::string> requires_python() const;

    /// Разобранный спецификатор `requires-python`.
    std::optional<VersionSpecifiers> parsed_requires_python() const;
};

} // namespace yv::workspace
