#pragma once

// yv-workspace: источники зависимостей, индексы, секции [tool.uv] / [tool.yv] и [build-system]
// Порт uv-workspace::pyproject::{Source, WorkspaceReference, ToolUv, ToolUvWorkspace, Index}

#include "yv/build_backend/settings.hpp"
#include "yv/globfilter.hpp"
#include "yv/normalize.hpp"
#include "yv/pep508.hpp"
#include "yv/pypi_types/conflicts.hpp"

#include <toml.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace yv::workspace {

// ============================================================================
// SourceError
// ============================================================================

/// Ошибка разбора секции `[tool.uv.sources]` / `[tool.yv.sources]`.
struct SourceError : public std::runtime_error {
    enum class Kind : uint8_t {
        InvalidSource,
        UnsupportedSourceType,
        InvalidWorkspaceReference,
        ConflictingKeys,
    };

    Kind kind{Kind::InvalidSource};
    std::string package;
    std::optional<std::string> hint_text;

    SourceError(Kind k, std::string msg, std::string pkg = {},
                std::optional<std::string> hint = std::nullopt)
        : std::runtime_error(std::move(msg))
        , kind(k)
        , package(std::move(pkg))
        , hint_text(std::move(hint)) {}
};

// ============================================================================
// WorkspaceReference: ссылка на текущий (bool) воркспейс или путь
// ============================================================================

/// Ссылка на воркспейс: `true`/`false` (текущий воркспейс) либо путь к другому воркспейсу.
struct WorkspaceReference {
    bool is_path{false};
    bool enabled{true};
    std::string path;

    static WorkspaceReference from_bool(bool b) {
        WorkspaceReference r;
        r.is_path = false;
        r.enabled = b;
        return r;
    }

    static WorkspaceReference from_path(std::string p) {
        WorkspaceReference r;
        r.is_path = true;
        r.enabled = true;
        r.path = std::move(p);
        return r;
    }

    bool operator==(const WorkspaceReference&) const = default;
};

// ============================================================================
// Source: источник зависимости в [tool.uv.sources]
// ============================================================================

/// Источник пакета (порт `uv_workspace::pyproject::Source`).
struct Source {
    enum class Kind : uint8_t {
        Registry,
        Git,
        Url,
        Path,
        Workspace,
    };

    Kind kind{Kind::Registry};

    // Общие фильтры: marker, extra, group.
    MarkerTree marker{MarkerTree::always_true()};
    std::optional<ExtraName> extra;
    std::optional<GroupName> group;

    // Registry
    std::string index;

    // Git
    std::string git;
    std::optional<std::string> subdirectory;
    std::optional<std::string> archive_path;
    std::optional<std::string> rev;
    std::optional<std::string> tag;
    std::optional<std::string> branch;
    std::optional<bool> lfs;

    // Url
    std::string url;

    // Path
    std::string path;
    std::optional<bool> editable;
    std::optional<bool> package;

    // Workspace
    WorkspaceReference workspace{WorkspaceReference::from_bool(true)};

    static Source parse_table(std::string_view package_name,
                              const std::string& raw_toml_or_table_json);

    /// Разобрать одну или несколько записей источника из значения toml11.
    static std::vector<Source> parse_toml_entry(std::string_view package_name,
                                                const ::toml::value& val);
};

// ============================================================================
// Index: описание индекса в [tool.uv.index] / [[tool.uv.index]]
// ============================================================================

/// Описание дополнительного/основного индекса Python-пакетов.
struct Index {
    std::string name;
    std::string url;
    bool default_index{false};
    bool explicit_index{false};
    std::optional<std::string> format;
    std::optional<std::string> publish_url;

    bool operator==(const Index&) const = default;
};

// ============================================================================
// BuildSystem: секция [build-system]
// ============================================================================

/// Секция `[build-system]` из PEP 517/518.
struct BuildSystem {
    std::vector<std::string> requires_;
    std::optional<std::string> build_backend;
    std::optional<std::vector<std::string>> backend_path;

    bool operator==(const BuildSystem&) const = default;
};

// ============================================================================
// WorkspaceConfig / ToolUvWorkspace: секция [tool.uv.workspace]
// ============================================================================

/// Конфигурация воркспейса (`[tool.uv.workspace]` / `[tool.yv.workspace]`).
struct WorkspaceConfig {
    std::vector<std::string> members;
    std::vector<std::string> exclude;

    bool operator==(const WorkspaceConfig&) const = default;
};

using ToolUvWorkspace = WorkspaceConfig;

// ============================================================================
// ToolUv: секция [tool.uv] / [tool.yv]
// ============================================================================

/// Конфигурация `[tool.uv]` (с поддержкой совместимого `[tool.yv]`).
struct ToolUv {
    std::optional<bool> managed;
    std::optional<bool> package;
    std::optional<DefaultGroups> default_groups;
    std::optional<std::vector<Requirement>> dev_dependencies;
    std::map<GroupName, std::string> dependency_groups_requires_python;
    std::optional<std::vector<Requirement>> constraint_dependencies;
    std::optional<std::vector<Requirement>> override_dependencies;

    std::optional<std::string> index_strategy;
    std::vector<Index> index;
    std::optional<Index> extra_index_url;
    std::vector<std::string> find_links;
    std::optional<std::string> prerelease;
    std::optional<std::string> resolution;
    std::optional<std::string> fork_strategy;
    std::optional<std::string> exclude_newer;
    std::vector<std::string> no_binary;
    std::vector<std::string> no_build;
    std::optional<bool> no_build_isolation;
    std::vector<PackageName> no_build_isolation_package;
    std::optional<bool> compile_bytecode;
    std::optional<std::string> link_mode;
    std::optional<std::string> python_preference;
    std::vector<MarkerTree> environments;
    std::vector<MarkerTree> required_environments;
    std::optional<std::string> publish_url;
    yv::pypi::Conflicts conflicts;
    std::map<PackageName, std::vector<Source>> sources;
    std::optional<ToolUvWorkspace> workspace;
    std::optional<yv::build_backend::BuildBackendSettings> build_backend;

    /// Разобрать таблицу `[tool.uv]` (или `[tool.yv]`) из toml11-значения.
    static ToolUv from_toml_table(const ::toml::value& table, std::string_view section_name);
};

/// Разбор URL индекса/публикации с проверкой схемы.
std::optional<std::string> validate_http_url(std::string_view raw);

/// Проверка зарезервированных имён пакетов/проектов (инструментальные коллизии).
bool is_reserved_package_name(std::string_view normalized_name);

} // namespace yv::workspace
