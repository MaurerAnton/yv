#pragma once

// yv-workspace: обнаружение воркспейса, пакетов и ProjectWorkspace
// Порт uv-workspace::workspace::{Workspace, WorkspaceMember, ProjectWorkspace, VirtualProject}

#include "yv/globfilter.hpp"
#include "yv/normalize.hpp"
#include "yv/pep508.hpp"
#include "yv/workspace/dependency_groups.hpp"
#include "yv/workspace/pyproject.hpp"
#include "yv/workspace/sources.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace yv::workspace {

// ============================================================================
// WorkspaceError
// ============================================================================

/// Ошибка обнаружения и проверки воркспейса (паритет с `WorkspaceError`).
class WorkspaceError : public std::runtime_error {
public:
    enum class Kind : uint8_t {
        MissingPyprojectToml,
        MissingPyprojectTomlMember,
        MissingProject,
        MissingWorkspace,
        NonWorkspace,
        NestedWorkspace,
        NoSuchMember,
        DuplicatePackage,
        DynamicNotAllowed,
        EditableConflict,
        Pattern,
        GlobWalk,
        Io,
        Toml,
        Conflicts,
        Normalize,
    };

    Kind kind{Kind::MissingPyprojectToml};
    std::filesystem::path path;
    std::string detail;

    WorkspaceError(Kind k, std::string msg, std::filesystem::path p = {},
                   std::string det = {})
        : std::runtime_error(std::move(msg))
        , kind(k)
        , path(std::move(p))
        , detail(std::move(det)) {}
};

// ============================================================================
// MemberDiscovery / DiscoveryOptions
// ============================================================================

/// Стратегия обнаружения участников воркспейса.
enum class MemberDiscovery : uint8_t {
    All,
    Existing,
    None,
    Ignore,
};

/// Опции обнаружения воркспейса.
struct DiscoveryOptions {
    std::optional<std::filesystem::path> stop_discovery_at;
    MemberDiscovery members{MemberDiscovery::All};
    std::set<std::filesystem::path> ignore_paths;
};

// ============================================================================
// PackageMember: участник воркспейса (пакет или виртуальный корень)
// ============================================================================

/// Участник воркспейса с разобранным `pyproject.toml` и метаданными PEP 621.
struct PackageMember {
    /// Абсолютный путь к каталогу участника.
    std::filesystem::path root_dir;
    /// Полный разобранный `pyproject.toml` участника.
    PyProjectToml pyproject_toml;
    /// Разобранные метаданные `[project]` (для пакетов).
    std::optional<ProjectMetadata> metadata;

    const std::filesystem::path& root() const noexcept { return root_dir; }
    const PyProjectToml& pyproject() const noexcept { return pyproject_toml; }
    const ProjectMetadata& project_metadata() const;
    ProjectName project_name() const;
    PackageName package_name() const;

    /// Получить `requires-python` участника (из `[project]` или группы по умолчанию).
    std::optional<std::string> requires_python() const;
};

// ============================================================================
// PackageManifest: метаданные + исходное дерево пакета
// ============================================================================

/// Информация об исходном дереве пакета.
struct SourceTreeInfo {
    std::filesystem::path path;
    bool operator==(const SourceTreeInfo&) const = default;
};

/// Сводный манифест пакета для резолвера и блокировки.
struct PackageManifest {
    PackageName name;
    std::optional<std::string> version;
    std::optional<std::string> requires_python;
    std::filesystem::path root;
    SourceTreeInfo source_tree_info;
    std::vector<Requirement> dependencies;
    std::vector<std::string> optional_dependencies_flat;
    PyProjectToml pyproject_toml;
};

// ============================================================================
// WorkspaceMember: облегчённое представление участника (совместимость)
// ============================================================================

/// Краткое описание участника воркспейса (совместимость с ранним API).
struct WorkspaceMember {
    std::string name;
    std::string root;  // относительный путь от корня воркспейса
    std::vector<std::string> dependencies;
    std::vector<std::string> dev_dependencies;
    std::vector<std::string> optional_dependencies;

    bool operator==(const WorkspaceMember&) const = default;
};

/// Совместимый псевдоним для богатой структуры участника.
using WorkspacePackage = PackageMember;

// ============================================================================
// ProjectConfig (совместимость с ранним API)
// ============================================================================

/// Конфигурация проекта из `pyproject.toml` (полный разбор через `PyProjectToml`).
class ProjectConfig {
public:
    ProjectConfig() = default;

    static std::optional<ProjectConfig> from_file(const std::filesystem::path& pyproject_path);
    static ProjectConfig from_toml(const std::string& toml_content);

    const std::string& name() const { return name_; }
    const std::string& version() const { return version_; }
    const std::string& description() const { return description_; }
    const std::string& python_requires() const { return python_requires_; }
    const std::string& readme() const { return readme_; }

    const std::vector<std::string>& dependencies() const { return deps_; }
    const std::vector<std::string>& dev_dependencies() const { return dev_deps_; }
    const std::vector<std::string>& optional_dependencies(const std::string& group) const;

    const std::string& build_backend() const { return build_backend_; }
    const std::vector<std::string>& build_requires() const { return build_requires_; }

    const std::vector<std::pair<std::string, std::string>>& scripts() const { return scripts_; }

    bool is_workspace_root() const { return workspace_.has_value(); }
    const std::optional<WorkspaceConfig>& workspace() const { return workspace_; }

    const std::optional<std::string>& tool_yv_source() const { return tool_yv_source_; }

private:
    std::string name_;
    std::string version_;
    std::string description_;
    std::string python_requires_{">=3.8"};
    std::string readme_{"README.md"};
    std::vector<std::string> deps_;
    std::vector<std::string> dev_deps_;
    std::map<std::string, std::vector<std::string>> optional_deps_;
    std::string build_backend_{"hatchling.build"};
    std::vector<std::string> build_requires_{"hatchling"};
    std::vector<std::pair<std::string, std::string>> scripts_;
    std::optional<WorkspaceConfig> workspace_;
    std::optional<std::string> tool_yv_source_;
};

// ============================================================================
// Workspace: корневой воркспейс с участниками
// ============================================================================

/// Воркспейс, состоящий из корневого каталога и набора участников.
class Workspace {
public:
    Workspace() = default;

    Workspace(std::filesystem::path root_dir,
              PyProjectToml pyproject_toml,
              std::map<PackageName, PackageMember> packages);

    /// Совместимость: найти корень воркспейса вверх по дереву (возвращает canonical-путь).
    static std::optional<std::filesystem::path> find_root(const std::filesystem::path& start);

    /// Совместимость: загрузить воркспейс из корня без строгих ошибок.
    static std::optional<Workspace> load(const std::filesystem::path& root);

    /// Найти ближайший корень воркспейса выше заданного каталога.
    static std::optional<std::filesystem::path> find_enclosing_workspace(
        const std::filesystem::path& start);

    /// Обнаружить воркспейс, содержащий указанный путь.
    static Workspace discover(const std::filesystem::path& path,
                              const DiscoveryOptions& options = DiscoveryOptions{});

    /// Попытаться обнаружить воркспейс без исключения.
    static std::optional<Workspace> try_discover(
        const std::filesystem::path& path,
        const DiscoveryOptions& options = DiscoveryOptions{}) noexcept;

    /// Корневой каталог воркспейса.
    const std::filesystem::path& root() const noexcept { return root_dir_; }
    const std::filesystem::path& install_path() const noexcept { return root_dir_; }

    /// Все пакеты-участники (нормализованное имя -> `PackageMember`).
    const std::map<PackageName, PackageMember>& packages() const noexcept { return packages_; }

    /// Текущий проект (корневой пакет, если присутствует).
    const PackageMember* current_project() const noexcept;

    /// Краткие описания участников (совместимость с ранним `Workspace::members()`).
    const std::vector<WorkspaceMember>& members() const noexcept { return legacy_members_; }

    /// Развёрнутые пути найденных участников.
    std::vector<std::filesystem::path> discover_members() const;

    /// Список манифестов пакетов.
    std::vector<PackageManifest> manifests() const;

    /// Корневой `pyproject.toml`.
    const PyProjectToml& pyproject_toml() const noexcept { return pyproject_toml_; }

    /// Совместимость: корневая конфигурация `ProjectConfig`.
    const ProjectConfig& root_config() const noexcept { return root_config_; }

    /// Исключённые шаблоны воркспейса (`exclude()` и `exclude_patterns()`).
    const std::vector<std::string>& exclude() const noexcept { return exclude_patterns_; }
    std::vector<std::string> exclude_patterns() const { return exclude_patterns_; }

    /// Является ли корень виртуальным (без `[project]` и без сборки пакета).
    bool is_virtual() const noexcept;

    /// Путь к файлу блокировки (`yv.lock` в корне воркспейса).
    std::filesystem::path lockfile_path() const;

    /// Найти богатого участника по нормализованному имени пакета.
    const PackageMember* find_package(const PackageName& name) const;
    const PackageMember* find_package(std::string_view name) const;

    /// Совместимость: найти краткое описание участника по имени.
    const WorkspaceMember* find_member(const std::string& name) const;

    /// Проверить, исключён ли путь правилами `workspace.exclude`.
    bool excludes(const std::filesystem::path& project_path) const;
    bool includes(const std::filesystem::path& project_path) const;

    /// Собрать все требования корня для выбранных extras и групп (с распространением маркеров).
    std::vector<Requirement> requirements(
        const std::vector<ExtraName>& extras = {},
        const std::vector<GroupName>& groups = {}) const;

    /// Развернуть `[dependency-groups]` корневого манифеста (с учётом `dev-dependencies`).
    FlatDependencyGroups dependency_groups() const;

    /// Группы по умолчанию корня.
    DefaultGroups default_groups() const { return pyproject_toml_.default_groups(); }

    /// Источники зависимостей корня.
    const std::map<PackageName, std::vector<Source>>& sources() const;

    /// Индексы корня.
    const std::vector<Index>& indexes() const;

private:
    std::filesystem::path root_dir_;
    PyProjectToml pyproject_toml_;
    std::map<PackageName, PackageMember> packages_;
    std::vector<WorkspaceMember> legacy_members_;
    ProjectConfig root_config_;
    std::vector<std::string> exclude_patterns_;
};

// ============================================================================
// Project: одиночный проект (пакет) в контексте его воркспейса
// ============================================================================

/// Проект (пакет) с ссылкой на содержащий его воркспейс.
class Project {
public:
    Project(PackageMember current_project,
            std::shared_ptr<Workspace> workspace);

    /// Обнаружить проект от указанного пути (бросает `WorkspaceError`).
    static Project discover(const std::filesystem::path& start_path,
                            const DiscoveryOptions& options = DiscoveryOptions{});

    /// Попытаться обнаружить проект от пути (возвращает `nullopt` при ошибке/отсутствии).
    static std::optional<Project> try_discover(
        const std::filesystem::path& start_path,
        const DiscoveryOptions& options = DiscoveryOptions{}) noexcept;

    /// Найти `pyproject.toml` вверх по дереву от `start_dir` и обнаружить проект.
    static Project find(const std::filesystem::path& start_dir);

    const std::filesystem::path& root() const noexcept { return current_project_.root_dir; }
    const PyProjectToml& pyproject_toml() const noexcept { return current_project_.pyproject_toml; }
    const PackageMember& current_project() const noexcept { return current_project_; }
    const PackageName& current_project_name() const;
    ProjectName project_name() const;
    const PackageName& package_name() const { return current_project_name(); }
    const std::string& name() const;

    /// Все участники воркспейса.
    const std::map<PackageName, PackageMember>& member_members() const;
    const std::map<PackageName, PackageMember>& packages() const;
    const Workspace& workspace() const noexcept { return *workspace_; }
    std::shared_ptr<Workspace> shared_workspace() const noexcept { return workspace_; }
    bool is_virtual() const noexcept { return workspace_->is_virtual(); }
    std::filesystem::path lockfile_path() const { return workspace_->lockfile_path(); }

    /// Манифесты всех пакетов воркспейса.
    std::vector<PackageManifest> manifests() const;

    /// Требования текущего проекта (с распространением маркеров extras и групп).
    std::vector<Requirement> requirements(
        const std::vector<ExtraName>& extras = {},
        const std::vector<GroupName>& groups = {}) const;

    /// Плоские группы зависимостей текущего проекта.
    FlatDependencyGroups dependency_groups() const;

    /// Секция `[build-system]` текущего проекта, если задана.
    const std::optional<BuildSystem>& build_system() const noexcept {
        return current_project_.pyproject_toml.build_system;
    }

    /// Разобранные `BuildRequires` из `[build-system].requires`.
    std::vector<Requirement> build_requires() const;

private:
    PackageMember current_project_;
    std::shared_ptr<Workspace> workspace_;
};

// ============================================================================
// ProjectWorkspace: вариант пакета или виртуального корня
// ============================================================================

/// Вариант обнаруженного проекта: пакет (`Project`) или виртуальный корень (`Workspace`).
class ProjectWorkspace {
public:
    enum class Kind : uint8_t {
        Package,
        Virtual,
    };

    static ProjectWorkspace from_project(Project project);
    static ProjectWorkspace from_workspace(Workspace workspace);

    static ProjectWorkspace discover(const std::filesystem::path& path,
                                     const DiscoveryOptions& options = DiscoveryOptions{});

    Kind kind() const noexcept { return kind_; }
    bool is_package() const noexcept { return kind_ == Kind::Package; }
    bool is_virtual() const noexcept { return kind_ == Kind::Virtual; }

    const Project& as_project() const;
    Project& as_project();
    const Workspace& as_workspace() const;
    Workspace& as_workspace();

    const Workspace& workspace() const;
    const PyProjectToml& pyproject_toml() const;
    const std::filesystem::path& root() const;
    std::optional<PackageName> project_name() const;

private:
    Kind kind_{Kind::Virtual};
    std::optional<Project> project_;
    std::optional<Workspace> workspace_;
};

} // namespace yv::workspace
