// yv-workspace: методы Workspace (пакеты, манифесты, проверки, требования)
#include "yv/workspace/workspace.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace yv::workspace {

namespace {

namespace fs = std::filesystem;

// Прочитать файл pyproject.toml целиком.
std::string read_file_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in.is_open()) {
        throw WorkspaceError(WorkspaceError::Kind::Io,
                             "Failed to open `" + p.string() + "`", p);
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

// Абсолютный нормализованный путь без требования существования конечного файла.
fs::path normalize_abs(const fs::path& p) {
    std::error_code ec;
    fs::path abs = fs::absolute(p, ec);
    if (ec) return p.lexically_normal();
    return abs.lexically_normal();
}

// Скомпилировать glob-паттерны воркспейса.
std::vector<yv::globfilter::PortableGlob> compile_globs(const std::vector<std::string>& raw) {
    std::vector<yv::globfilter::PortableGlob> out;
    out.reserve(raw.size());
    for (const auto& pat : raw) {
        try {
            out.push_back(yv::globfilter::PortableGlob::parse(
                pat, yv::globfilter::PortableGlobParser::Uv));
        } catch (...) {
        }
    }
    return out;
}

// Проверить совпадение относительного пути хотя бы с одним glob-паттерном.
bool matches_any(const std::vector<yv::globfilter::PortableGlob>& globs, std::string_view rel) {
    for (const auto& g : globs) {
        if (g.is_match(rel)) return true;
    }
    return false;
}

// Заполнить устаревший `WorkspaceMember` из богатого `PackageMember`.
WorkspaceMember make_legacy_member(const PackageMember& pkg, const fs::path& ws_root) {
    WorkspaceMember lm;
    if (pkg.metadata.has_value()) {
        lm.name = pkg.metadata->name.raw();
        lm.dependencies = pkg.metadata->dependencies;
        for (const auto& [_, deps] : pkg.metadata->optional_dependencies) {
            lm.optional_dependencies.insert(lm.optional_dependencies.end(), deps.begin(), deps.end());
        }
    } else {
        lm.name = pkg.root_dir.filename().string();
    }
    std::error_code ec;
    fs::path rel = fs::relative(pkg.root_dir, ws_root, ec);
    lm.root = ec ? pkg.root_dir.filename().string() : rel.generic_string();
    if (pkg.pyproject_toml.tool_uv.has_value() &&
        pkg.pyproject_toml.tool_uv->dev_dependencies.has_value()) {
        for (const auto& req : *pkg.pyproject_toml.tool_uv->dev_dependencies) {
            lm.dev_dependencies.push_back(req.to_string());
        }
    } else if (pkg.pyproject_toml.dependency_groups.has_value()) {
        for (const auto& [grp, specs] : pkg.pyproject_toml.dependency_groups->entries) {
            if (grp.as_str() == "dev") {
                for (const auto& sp : specs) {
                    if (sp.kind == yv::pypi::DependencyGroupSpecifier::Kind::Requirement) {
                        lm.dev_dependencies.push_back(sp.requirement_str);
                    }
                }
            }
        }
    }
    return lm;
}

} // namespace

Workspace::Workspace(fs::path root_dir,
                     PyProjectToml pyproject_toml,
                     std::map<PackageName, PackageMember> packages)
    : root_dir_(std::move(root_dir))
    , pyproject_toml_(std::move(pyproject_toml))
    , packages_(std::move(packages)) {
    if (auto ws_cfg = pyproject_toml_.workspace_config(); ws_cfg.has_value()) {
        exclude_patterns_ = ws_cfg->exclude;
    }
    legacy_members_.reserve(packages_.size());
    for (const auto& [_, pkg] : packages_) {
        legacy_members_.push_back(make_legacy_member(pkg, root_dir_));
    }
}

const PackageMember* Workspace::current_project() const noexcept {
    if (pyproject_toml_.project.has_value()) {
        PackageName pkg = pyproject_toml_.project->name.as_package_name();
        if (auto it = packages_.find(pkg); it != packages_.end() &&
            it->second.root_dir == root_dir_) {
            return &it->second;
        }
    }
    return nullptr;
}

std::vector<fs::path> Workspace::discover_members() const {
    std::vector<fs::path> out;
    out.reserve(packages_.size());
    for (const auto& [_, pkg] : packages_) {
        out.push_back(pkg.root_dir);
    }
    return out;
}


std::vector<PackageManifest> Workspace::manifests() const {
    std::vector<PackageManifest> out;
    out.reserve(packages_.size());
    for (const auto& [pkg_name, member] : packages_) {
        PackageManifest mf;
        mf.name = pkg_name;
        mf.root = member.root_dir;
        mf.source_tree_info.path = member.root_dir;
        mf.pyproject_toml = member.pyproject_toml;
        if (member.metadata.has_value()) {
            mf.version = member.metadata->version;
            mf.requires_python = member.metadata->requires_python;
            for (const auto& dep : member.metadata->dependencies) {
                try {
                    mf.dependencies.push_back(Requirement::parse(dep));
                } catch (...) {
                    // Пропускаем некорректное требование.
                }
            }
            for (const auto& [extra, deps] : member.metadata->optional_dependencies) {
                for (const auto& d : deps) mf.optional_dependencies_flat.push_back(d);
            }
        }
        out.push_back(std::move(mf));
    }
    return out;
}

bool Workspace::is_virtual() const noexcept {
    if (!pyproject_toml_.project.has_value()) return true;
    if (auto explicit_pkg = pyproject_toml_.tool_uv_package(); explicit_pkg.has_value()) {
        return !(*explicit_pkg);
    }
    return false;
}

fs::path Workspace::lockfile_path() const {
    return root_dir_ / "yv.lock";
}

const PackageMember* Workspace::find_package(const PackageName& name) const {
    auto it = packages_.find(name);
    return it != packages_.end() ? &it->second : nullptr;
}

const PackageMember* Workspace::find_package(std::string_view name) const {
    auto parsed = PackageName::try_parse(name);
    if (!parsed.has_value()) return nullptr;
    return find_package(*parsed);
}

const WorkspaceMember* Workspace::find_member(const std::string& name) const {
    for (const auto& m : legacy_members_) {
        if (m.name == name) return &m;
    }
    return nullptr;
}

bool Workspace::excludes(const fs::path& project_path) const {
    if (exclude_patterns_.empty()) return false;
    fs::path rel = project_path.lexically_relative(root_dir_);
    auto ex_globs = compile_globs(exclude_patterns_);
    return matches_any(ex_globs, rel.generic_string());
}

bool Workspace::includes(const fs::path& project_path) const {
    fs::path norm = project_path.lexically_normal();
    for (const auto& [_, member] : packages_) {
        if (member.root_dir == norm) return true;
    }
    auto ws_cfg = pyproject_toml_.workspace_config();
    if (!ws_cfg.has_value()) return false;
    fs::path rel = project_path.lexically_relative(root_dir_);
    auto m_globs = compile_globs(ws_cfg->members);
    return matches_any(m_globs, rel.generic_string());
}

const std::map<PackageName, std::vector<Source>>& Workspace::sources() const {
    static const std::map<PackageName, std::vector<Source>> empty;
    if (pyproject_toml_.tool_uv.has_value()) return pyproject_toml_.tool_uv->sources;
    return empty;
}

const std::vector<Index>& Workspace::indexes() const {
    static const std::vector<Index> empty;
    if (pyproject_toml_.tool_uv.has_value()) return pyproject_toml_.tool_uv->index;
    return empty;
}

FlatDependencyGroups Workspace::dependency_groups() const {
    yv::pypi::DependencyGroups groups;
    if (pyproject_toml_.dependency_groups.has_value()) {
        groups = *pyproject_toml_.dependency_groups;
    }
    std::optional<PackageName> pkg;
    if (pyproject_toml_.project.has_value()) {
        pkg = pyproject_toml_.project->name.as_package_name();
    }
    std::optional<std::vector<Requirement>> dev_deps;
    std::map<GroupName, std::string> settings_rp;
    if (pyproject_toml_.tool_uv.has_value()) {
        if (pyproject_toml_.tool_uv->dev_dependencies.has_value()) {
            dev_deps = pyproject_toml_.tool_uv->dev_dependencies;
        }
        settings_rp = pyproject_toml_.tool_uv->dependency_groups_requires_python;
    }
    return FlatDependencyGroups::from_pyproject_toml(
        (root_dir_ / "pyproject.toml").string(), groups, pkg, dev_deps, settings_rp);
}

std::vector<Requirement> Workspace::requirements(
    const std::vector<ExtraName>& extras,
    const std::vector<GroupName>& groups) const {
    std::vector<Requirement> out;
    if (!pyproject_toml_.project.has_value()) return out;
    const auto& proj = *pyproject_toml_.project;

    // Базовые зависимости [project].dependencies.
    for (const auto& dep_str : proj.dependencies) {
        out.push_back(Requirement::parse(dep_str));
    }

    // Опциональные зависимости с присоединением маркера `extra == '...'`.
    for (const auto& extra : extras) {
        auto it = proj.optional_dependencies.find(extra);
        if (it == proj.optional_dependencies.end()) continue;
        MarkerTree extra_marker = MarkerTree::expression(
            MarkerExpression::make_extra(extra.as_str(), ExtraOperator::Equal));
        for (const auto& dep_str : it->second) {
            Requirement req = Requirement::parse(dep_str);
            req.marker.and_with(extra_marker);
            out.push_back(std::move(req));
        }
    }

    // Группы зависимостей PEP 735 с распространением маркера `dependency_groups in '...'`.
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



std::optional<fs::path> Workspace::find_enclosing_workspace(const fs::path& start) {
    fs::path current = normalize_abs(start);
    std::error_code ec;
    while (true) {
        fs::path pyproject = current / "pyproject.toml";
        if (fs::exists(pyproject, ec) && fs::is_regular_file(pyproject, ec)) {
            try {
                auto parsed = PyProjectToml::from_toml_str(read_file_text(pyproject),
                                                           pyproject.string());
                if (parsed.is_workspace_root()) {
                    return current;
                }
            } catch (...) {
                // Игнорируем ошибки разбора промежуточных pyproject.toml.
            }
        }
        fs::path parent = current.parent_path();
        if (parent == current || parent.empty()) break;
        current = parent;
    }
    return std::nullopt;
}

std::optional<fs::path> Workspace::find_root(const fs::path& start) {
    auto found = find_enclosing_workspace(start);
    if (!found.has_value()) return std::nullopt;
    std::error_code ec;
    fs::path canonical = fs::canonical(*found, ec);
    if (!ec) return canonical;
    return *found;
}

std::optional<Workspace> Workspace::try_discover(const fs::path& path,
                                                 const DiscoveryOptions& options) noexcept {
    try {
        return discover(path, options);
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<Workspace> Workspace::load(const fs::path& root) {
    DiscoveryOptions opts;
    opts.members = MemberDiscovery::Existing;
    return try_discover(root, opts);
}


} // namespace yv::workspace
