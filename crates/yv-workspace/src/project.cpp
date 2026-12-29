// yv-workspace: реализации Project, ProjectWorkspace и совместимого ProjectConfig
#include "yv/workspace/workspace.hpp"
#include <toml.hpp>

#include <fstream>
#include <sstream>

namespace yv::workspace {

namespace {
namespace fs = std::filesystem;

// Проверить, содержит ли каталог файл pyproject.toml.
bool has_pyproject(const fs::path& dir) {
    std::error_code ec;
    fs::path pp = dir / "pyproject.toml";
    return fs::exists(pp, ec) && fs::is_regular_file(pp, ec);
}

// Преобразовать `PyProjectToml` в совместимый `ProjectConfig`.
ProjectConfig make_legacy_config(const PyProjectToml& parsed) {
    return ProjectConfig{}; // конкретное заполнение реализовано ниже через from_toml
}
} // namespace

// ============================================================================
// ProjectConfig (совместимость с ранним API)
// ============================================================================

std::optional<ProjectConfig> ProjectConfig::from_file(const fs::path& pyproject_path) {
    std::ifstream in(pyproject_path, std::ios::binary);
    if (!in.is_open()) return std::nullopt;
    std::ostringstream oss;
    oss << in.rdbuf();
    return from_toml(oss.str());
}

ProjectConfig ProjectConfig::from_toml(const std::string& toml_content) {
    ProjectConfig cfg;
    if (toml_content.empty()) return cfg;

    // Используем полноценный парсер PyProjectToml (при ошибке разбора возвращаем дефолты).
    PyProjectToml parsed;
    try {
        parsed = PyProjectToml::from_toml_str(toml_content, "pyproject.toml");
    } catch (...) {
        return cfg;
    }

    if (parsed.project.has_value()) {
        const auto& proj = *parsed.project;
        cfg.name_ = proj.name.raw();
        if (proj.version.has_value()) cfg.version_ = *proj.version;
        if (proj.description.has_value()) cfg.description_ = *proj.description;
        if (proj.requires_python.has_value()) cfg.python_requires_ = *proj.requires_python;
        if (proj.readme.has_value() && !proj.readme->path.empty()) {
            cfg.readme_ = proj.readme->path;
        }
        cfg.deps_ = proj.dependencies;
        for (const auto& [extra, deps] : proj.optional_dependencies) {
            cfg.optional_deps_.emplace(extra.as_str(), deps);
        }
        for (const auto& [k, v] : proj.scripts) {
            cfg.scripts_.emplace_back(k, v);
        }
    }

    // Совместимость со старым форматом тестов: верхнеуровневая секция `[optional-dependencies]`.
    if (cfg.optional_deps_.empty()) {
        try {
            auto raw_toml = ::toml::parse_str(toml_content);
            if (raw_toml.is_table() && raw_toml.as_table().contains("optional-dependencies") &&
                raw_toml.as_table().at("optional-dependencies").is_table()) {
                for (const auto& [grp, arr] : raw_toml.as_table().at("optional-dependencies").as_table()) {
                    if (!arr.is_array()) continue;
                    std::vector<std::string> deps;
                    for (const auto& item : arr.as_array()) {
                        if (item.is_string()) deps.push_back(item.as_string());
                    }
                    cfg.optional_deps_.emplace(grp, std::move(deps));
                }
            }
        } catch (...) {
        }
    }

    if (parsed.build_system.has_value()) {
        const auto& bs = *parsed.build_system;
        if (bs.build_backend.has_value()) cfg.build_backend_ = *bs.build_backend;
        if (!bs.requires_.empty()) cfg.build_requires_ = bs.requires_;
    }

    if (parsed.workspace_config().has_value()) {
        cfg.workspace_ = *parsed.workspace_config();
    }

    if (parsed.tool_uv.has_value() && parsed.tool_uv->dev_dependencies.has_value()) {
        for (const auto& req : *parsed.tool_uv->dev_dependencies) {
            cfg.dev_deps_.push_back(req.to_string());
        }
    }

    return cfg;
}

const std::vector<std::string>& ProjectConfig::optional_dependencies(
    const std::string& group) const {
    static const std::vector<std::string> empty;
    auto it = optional_deps_.find(group);
    return it != optional_deps_.end() ? it->second : empty;
}

// ============================================================================
// Project
// ============================================================================

Project::Project(PackageMember current_project, std::shared_ptr<Workspace> workspace)
    : current_project_(std::move(current_project))
    , workspace_(std::move(workspace)) {
    if (!workspace_) {
        throw WorkspaceError(WorkspaceError::Kind::MissingWorkspace,
                             "Project requires a valid workspace",
                             current_project_.root_dir);
    }
}

const PackageName& Project::current_project_name() const {
    return current_project_.package_name();
}

ProjectName Project::project_name() const {
    return current_project_.project_name();
}

const std::string& Project::name() const {
    return current_project_.project_metadata().name.raw();
}

const std::map<PackageName, PackageMember>& Project::member_members() const {
    return workspace_->packages();
}

const std::map<PackageName, PackageMember>& Project::packages() const {
    return workspace_->packages();
}

std::vector<PackageManifest> Project::manifests() const {
    return workspace_->manifests();
}

FlatDependencyGroups Project::dependency_groups() const {
    yv::pypi::DependencyGroups groups;
    if (current_project_.pyproject_toml.dependency_groups.has_value()) {
        groups = *current_project_.pyproject_toml.dependency_groups;
    }
    std::optional<PackageName> pkg = current_project_name();
    std::optional<std::vector<Requirement>> dev_deps;
    std::map<GroupName, std::string> settings_rp;
    if (current_project_.pyproject_toml.tool_uv.has_value()) {
        if (current_project_.pyproject_toml.tool_uv->dev_dependencies.has_value()) {
            dev_deps = current_project_.pyproject_toml.tool_uv->dev_dependencies;
        }
        settings_rp = current_project_.pyproject_toml.tool_uv->dependency_groups_requires_python;
    }
    return FlatDependencyGroups::from_pyproject_toml(
        (current_project_.root_dir / "pyproject.toml").string(),
        groups, pkg, dev_deps, settings_rp);
}

std::vector<Requirement> Project::requirements(const std::vector<ExtraName>& extras,
                                               const std::vector<GroupName>& groups) const {
    std::vector<Requirement> out;
    if (!current_project_.metadata.has_value()) return out;
    const auto& meta = *current_project_.metadata;

    // Базовые зависимости [project].dependencies.
    for (const auto& dep_str : meta.dependencies) {
        out.push_back(Requirement::parse(dep_str));
    }

    // Опциональные зависимости [project.optional-dependencies] с маркером extra == '...'.
    for (const auto& extra : extras) {
        auto it = meta.optional_dependencies.find(extra);
        if (it == meta.optional_dependencies.end()) continue;
        MarkerTree extra_marker = MarkerTree::expression(
            MarkerExpression::make_extra(extra.as_str(), ExtraOperator::Equal));
        for (const auto& dep_str : it->second) {
            Requirement req = Requirement::parse(dep_str);
            req.marker.and_with(extra_marker);
            out.push_back(std::move(req));
        }
    }

    // Группы зависимостей PEP 735: раскрываем транзитивные include-group
    // и присоединяем маркер `dependency_groups in '<group>'`.
    if (!groups.empty()) {
        FlatDependencyGroups flat = dependency_groups();
        for (const auto& grp : groups) {
            const FlatDependencyGroup* fg = flat.get(grp);
            if (!fg) continue;
            MarkerExpression group_expr;
            group_expr.kind = MarkerExpression::Kind::List;
            group_expr.list_key = MarkerValueList::DependencyGroups;
            group_expr.list_value = grp.as_str();
            group_expr.list_operator = ContainerOperator::In;
            MarkerTree grp_marker = MarkerTree::expression(group_expr);
            for (const Requirement& req : fg->requirements) {
                Requirement copy = req;
                copy.marker.and_with(grp_marker);
                out.push_back(std::move(copy));
            }
        }
    }

    return out;
}

std::vector<Requirement> Project::build_requires() const {
    std::vector<Requirement> out;
    if (!current_project_.pyproject_toml.build_system.has_value()) return out;
    for (const auto& raw : current_project_.pyproject_toml.build_system->requires_) {
        out.push_back(Requirement::parse(raw));
    }
    return out;
}

Project Project::discover(const fs::path& start_path, const DiscoveryOptions& options) {
    Workspace ws = Workspace::discover(start_path, options);
    auto shared_ws = std::make_shared<Workspace>(std::move(ws));

    std::error_code ec;
    fs::path abs = fs::absolute(start_path, ec).lexically_normal();
    if (fs::is_regular_file(abs, ec) && abs.filename() == "pyproject.toml") {
        abs = abs.parent_path();
    }

    // Ищем ближайший пакет, чей каталог является предком start_path, либо сам корень.
    const PackageMember* matched = nullptr;
    std::size_t best_len = 0;
    for (const auto& [_, member] : shared_ws->packages()) {
        std::string m_str = member.root_dir.generic_string();
        std::string s_str = abs.generic_string();
        if (member.root_dir == abs ||
            (s_str.starts_with(m_str) &&
             (s_str.size() == m_str.size() || s_str[m_str.size()] == '/'))) {
            if (m_str.size() >= best_len) {
                best_len = m_str.size();
                matched = &member;
            }
        }
    }

    if (!matched) {
        if (shared_ws->pyproject_toml().project.has_value()) {
            PackageMember root_member;
            root_member.root_dir = shared_ws->root();
            root_member.pyproject_toml = shared_ws->pyproject_toml();
            root_member.metadata = shared_ws->pyproject_toml().project;
            return Project(std::move(root_member), std::move(shared_ws));
        }
        throw WorkspaceError(WorkspaceError::Kind::MissingProject,
                             "No `project` table found in: " + abs.string(), abs);
    }

    return Project(*matched, std::move(shared_ws));
}

std::optional<Project> Project::try_discover(const fs::path& start_path,
                                             const DiscoveryOptions& options) noexcept {
    try {
        return discover(start_path, options);
    } catch (...) {
        return std::nullopt;
    }
}

Project Project::find(const fs::path& start_dir) {
    std::error_code ec;
    fs::path cur = fs::absolute(start_dir, ec).lexically_normal();
    if (fs::is_regular_file(cur, ec)) {
        cur = cur.parent_path();
    }
    while (true) {
        if (has_pyproject(cur)) {
            return discover(cur);
        }
        fs::path parent = cur.parent_path();
        if (parent == cur || parent.empty()) break;
        cur = parent;
    }
    // Фолбэк: попробуем обнаружить воркспейс по исходному пути (бросит MissingPyprojectToml).
    return discover(start_dir);
}

// ============================================================================
// ProjectWorkspace
// ============================================================================

ProjectWorkspace ProjectWorkspace::from_project(Project project) {
    ProjectWorkspace pw;
    pw.kind_ = Kind::Package;
    pw.project_ = std::move(project);
    return pw;
}

ProjectWorkspace ProjectWorkspace::from_workspace(Workspace workspace) {
    ProjectWorkspace pw;
    pw.kind_ = Kind::Virtual;
    pw.workspace_ = std::move(workspace);
    return pw;
}

ProjectWorkspace ProjectWorkspace::discover(const fs::path& path,
                                            const DiscoveryOptions& options) {
    Workspace ws = Workspace::discover(path, options);
    if (!ws.is_virtual() && ws.pyproject_toml().project.has_value()) {
        auto shared_ws = std::make_shared<Workspace>(std::move(ws));
        PackageMember root_member;
        root_member.root_dir = shared_ws->root();
        root_member.pyproject_toml = shared_ws->pyproject_toml();
        root_member.metadata = shared_ws->pyproject_toml().project;
        return from_project(Project(std::move(root_member), std::move(shared_ws)));
    }
    return from_workspace(std::move(ws));
}

const Project& ProjectWorkspace::as_project() const {
    if (!project_.has_value()) {
        throw WorkspaceError(WorkspaceError::Kind::MissingProject,
                             "ProjectWorkspace is a virtual workspace, not a package project");
    }
    return *project_;
}

Project& ProjectWorkspace::as_project() {
    if (!project_.has_value()) {
        throw WorkspaceError(WorkspaceError::Kind::MissingProject,
                             "ProjectWorkspace is a virtual workspace, not a package project");
    }
    return *project_;
}

const Workspace& ProjectWorkspace::as_workspace() const {
    if (workspace_.has_value()) return *workspace_;
    if (project_.has_value()) return project_->workspace();
    throw WorkspaceError(WorkspaceError::Kind::MissingWorkspace,
                         "ProjectWorkspace has neither workspace nor project");
}

Workspace& ProjectWorkspace::as_workspace() {
    if (workspace_.has_value()) return *workspace_;
    throw WorkspaceError(WorkspaceError::Kind::MissingWorkspace,
                         "ProjectWorkspace is a package project, not a virtual workspace");
}

const Workspace& ProjectWorkspace::workspace() const {
    return as_workspace();
}

const PyProjectToml& ProjectWorkspace::pyproject_toml() const {
    if (project_.has_value()) return project_->pyproject_toml();
    return workspace_->pyproject_toml();
}

const fs::path& ProjectWorkspace::root() const {
    if (project_.has_value()) return project_->root();
    return workspace_->root();
}

std::optional<PackageName> ProjectWorkspace::project_name() const {
    if (project_.has_value()) return project_->current_project_name();
    return std::nullopt;
}

} // namespace yv::workspace
