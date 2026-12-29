// yv-workspace: обнаружение воркспейса и развёртка members/exclude glob-паттернов
#include "yv/workspace/workspace.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace yv::workspace {

namespace {

namespace fs = std::filesystem;

// Абсолютный нормализованный путь без требования существования конечного файла.
fs::path normalize_abs(const fs::path& p) {
    std::error_code ec;
    fs::path abs = fs::absolute(p, ec);
    if (ec) return p.lexically_normal();
    return abs.lexically_normal();
}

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

// Проверить, содержит ли строка glob-метасимволы.
bool has_glob_meta(std::string_view s) {
    return s.find_first_of("*?[") != std::string_view::npos;
}

// Каталоги, которые не следует обходить при поиске участников.
bool should_skip_dir(std::string_view name) {
    return name == ".git" || name == ".venv" || name == ".hg" ||
           name == ".svn" || name == "node_modules" || name == "__pycache__" ||
           name == "target" || name == "dist" || name == ".tox" || name == ".mypy_cache";
}

// Скомпилировать glob-паттерны воркспейса.
std::vector<yv::globfilter::PortableGlob> compile_globs(const std::vector<std::string>& raw) {
    std::vector<yv::globfilter::PortableGlob> out;
    out.reserve(raw.size());
    for (const auto& pat : raw) {
        try {
            out.push_back(yv::globfilter::PortableGlob::parse(
                pat, yv::globfilter::PortableGlobParser::Uv));
        } catch (const std::exception& e) {
            throw WorkspaceError(WorkspaceError::Kind::Pattern,
                                 "Failed to parse glob pattern `" + pat + "`: " + e.what());
        }
    }
    return out;
}

// Проверить, соответствует ли относительный путь (generic) хотя бы одному glob.
bool matches_any(const std::vector<yv::globfilter::PortableGlob>& globs,
                 std::string_view rel_generic) {
    for (const auto& g : globs) {
        if (g.is_match(rel_generic)) return true;
    }
    return false;
}

// Разобрать одного участника по каталогу.
PackageMember load_package_at(const fs::path& dir,
                              bool is_workspace_root,
                              MemberDiscovery mode,
                              const std::string& pattern_for_err) {
    fs::path pyproject_path = dir / "pyproject.toml";
    std::error_code ec;
    bool exists = fs::exists(pyproject_path, ec) && fs::is_regular_file(pyproject_path, ec);

    if (!exists) {
        if (mode == MemberDiscovery::All) {
            throw WorkspaceError(
                WorkspaceError::Kind::MissingPyprojectTomlMember,
                "Workspace member `" + dir.string() +
                    "` is missing a `pyproject.toml` (matches: `" + pattern_for_err + "`)",
                dir, pattern_for_err);
        }
        throw WorkspaceError(WorkspaceError::Kind::Io,
                             "Missing `pyproject.toml` in member directory: " + dir.string(), dir);
    }

    std::string raw = read_file_text(pyproject_path);
    PyProjectToml tomllib;
    try {
        tomllib = PyProjectToml::from_toml_str(raw, pyproject_path.string());
    } catch (const PyprojectTomlError& e) {
        throw WorkspaceError(WorkspaceError::Kind::Toml,
                             "Failed to parse: " + pyproject_path.string() + ": " + e.what(),
                             pyproject_path);
    }

    // Вложенные воркспейсы не поддерживаются (кроме самого корня).
    if (!is_workspace_root && tomllib.is_workspace_root()) {
        throw WorkspaceError(
            WorkspaceError::Kind::NestedWorkspace,
            "Nested workspaces are not supported, but workspace member has a "
            "`tool.uv.workspace` table: " + dir.string(),
            dir);
    }

    PackageMember member;
    member.root_dir = dir;
    member.pyproject_toml = std::move(tomllib);
    if (member.pyproject_toml.project.has_value()) {
        member.metadata = member.pyproject_toml.project;
    }
    return member;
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

// ============================================================================
// Workspace::discover
// ============================================================================

Workspace Workspace::discover(const fs::path& path, const DiscoveryOptions& options) {
    fs::path abs = normalize_abs(path);
    std::error_code ec;

    // Если передан файл pyproject.toml, поднимаемся к его родительскому каталогу.
    if (fs::is_regular_file(abs, ec) && abs.filename() == "pyproject.toml") {
        abs = abs.parent_path();
    }

    // Ищем ближайший каталог с pyproject.toml.
    std::optional<fs::path> found_dir;
    {
        fs::path cur = abs;
        while (true) {
            fs::path pp = cur / "pyproject.toml";
            if (fs::exists(pp, ec) && fs::is_regular_file(pp, ec)) {
                found_dir = cur;
                break;
            }
            fs::path parent = cur.parent_path();
            if (parent == cur || parent.empty()) break;
            cur = parent;
        }
    }
    if (!found_dir.has_value()) {
        throw WorkspaceError(WorkspaceError::Kind::MissingPyprojectToml,
                             "No `pyproject.toml` found in current directory or any parent "
                             "directory",
                             abs);
    }

    const fs::path project_dir = *found_dir;
    const fs::path project_pyproject = project_dir / "pyproject.toml";
    PyProjectToml project_toml;
    try {
        project_toml = PyProjectToml::from_toml_str(read_file_text(project_pyproject),
                                                    project_pyproject.string());
    } catch (const PyprojectTomlError& e) {
        throw WorkspaceError(WorkspaceError::Kind::Toml,
                             "Failed to parse: " + project_pyproject.string() + ": " + e.what(),
                             project_pyproject);
    }

    // Проект помечен как неуправляемый (tool.uv.managed = false).
    if (!project_toml.is_managed()) {
        throw WorkspaceError(WorkspaceError::Kind::NonWorkspace,
                             "The project is marked as unmanaged: " + project_dir.string(),
                             project_dir);
    }

    fs::path ws_root = project_dir;
    PyProjectToml ws_toml = project_toml;
    std::optional<fs::path> explicit_member_dir;

    if (!project_toml.is_workspace_root()) {
        if (!project_toml.project.has_value()) {
            throw WorkspaceError(WorkspaceError::Kind::MissingProject,
                                 "No `project` table found in: " + project_pyproject.string(),
                                 project_pyproject);
        }
        // Ищем явный корень воркспейса выше по дереву.
        fs::path cur = project_dir.parent_path();
        while (!cur.empty() && cur != cur.parent_path()) {
            fs::path pp = cur / "pyproject.toml";
            if (fs::exists(pp, ec) && fs::is_regular_file(pp, ec)) {
                try {
                    auto cand = PyProjectToml::from_toml_str(read_file_text(pp), pp.string());
                    if (cand.is_workspace_root()) {
                        // Проверяем, не исключён ли текущий проект правилами exclude.
                        fs::path rel = project_dir.lexically_relative(cur);
                        bool excluded = false;
                        if (auto wcfg = cand.workspace_config(); wcfg.has_value()) {
                            auto ex_globs = compile_globs(wcfg->exclude);
                            excluded = matches_any(ex_globs, rel.generic_string());
                        }
                        if (!excluded) {
                            ws_root = cur;
                            ws_toml = std::move(cand);
                            explicit_member_dir = project_dir;
                        }
                        break;
                    }
                } catch (...) {
                    // Пропускаем невалидный промежуточный манифест.
                }
            }
            fs::path parent = cur.parent_path();
            if (parent == cur) break;
            cur = parent;
        }
    }

    // Собираем участников воркспейса.
    std::map<PackageName, PackageMember> packages;
    if (auto wcfg = ws_toml.workspace_config(); wcfg.has_value()) {
        auto e_globs = compile_globs(wcfg->exclude);

        auto add_package = [&](const fs::path& member_dir, bool is_root,
                               const std::string& pattern_for_err) {
            if (options.members == MemberDiscovery::None) return;
            if (options.members == MemberDiscovery::Ignore) {
                if (options.ignore_paths.find(member_dir) != options.ignore_paths.end()) return;
            }
            if (options.stop_discovery_at.has_value() &&
                !member_dir.string().starts_with(options.stop_discovery_at->string())) {
                return;
            }
            fs::path rel = member_dir.lexically_relative(ws_root);
            std::string rel_gen = rel.generic_string();
            if (rel_gen == ".") rel_gen = "";
            if (!e_globs.empty() && !rel_gen.empty() && matches_any(e_globs, rel_gen)) {
                return;
            }

            std::error_code ec2;
            fs::path pp = member_dir / "pyproject.toml";
            if (!fs::exists(pp, ec2) || !fs::is_regular_file(pp, ec2)) {
                if (options.members == MemberDiscovery::Existing) return;
                if (is_root) return;
                throw WorkspaceError(
                    WorkspaceError::Kind::MissingPyprojectTomlMember,
                    "Workspace member `" + member_dir.string() +
                        "` is missing a `pyproject.toml` (matches: `" + pattern_for_err + "`)",
                    member_dir, pattern_for_err);
            }

            auto member = load_package_at(member_dir, is_root, options.members, pattern_for_err);
            PackageName key = member.metadata.has_value()
                ? member.package_name()
                : PackageName::parse(member_dir.filename().string());
            if (auto existing = packages.find(key); existing != packages.end() &&
                existing->second.root_dir != member.root_dir) {
                throw WorkspaceError(
                    WorkspaceError::Kind::DuplicatePackage,
                    "Two workspace members are both named `" + key.as_str() + "`: `" +
                        existing->second.root_dir.string() + "` and `" +
                        member_dir.string() + "`",
                    member_dir);
            }
            packages.insert_or_assign(std::move(key), std::move(member));
        };

        // Разворачиваем каждый паттерн members.
        for (const auto& pattern : wcfg->members) {
            if (pattern == ".") {
                add_package(ws_root, true, pattern);
                continue;
            }
            if (!has_glob_meta(pattern)) {
                fs::path target = (ws_root / pattern).lexically_normal();
                std::error_code ec2;
                if (!fs::exists(target, ec2)) {
                    if (options.members == MemberDiscovery::Existing) continue;
                    throw WorkspaceError(
                        WorkspaceError::Kind::MissingPyprojectTomlMember,
                        "Workspace member `" + target.string() +
                            "` is missing a `pyproject.toml` (matches: `" + pattern + "`)",
                        target, pattern);
                }
                add_package(target, target == ws_root, pattern);
                continue;
            }

            // Глоб-паттерн: обходим дерево от корня воркспейса.
            yv::globfilter::PortableGlob glob;
            try {
                glob = yv::globfilter::PortableGlob::parse(
                    pattern, yv::globfilter::PortableGlobParser::Uv);
            } catch (const std::exception& e) {
                throw WorkspaceError(WorkspaceError::Kind::Pattern,
                                     "Failed to parse glob `" + pattern + "`: " + e.what());
            }

            std::error_code iter_ec;
            fs::recursive_directory_iterator it(ws_root, iter_ec);
            fs::recursive_directory_iterator end;
            while (!iter_ec && it != end) {
                const auto& entry = *it;
                std::error_code entry_ec;
                if (!entry.is_directory(entry_ec)) {
                    ++it;
                    continue;
                }
                std::string name = entry.path().filename().string();
                if (should_skip_dir(name)) {
                    it.disable_recursion_pending();
                    ++it;
                    continue;
                }
                fs::path rel = entry.path().lexically_relative(ws_root);
                std::string rel_gen = rel.generic_string();
                // Не заходим в исключённые каталоги.
                if (!e_globs.empty() &&
                    (matches_any(e_globs, rel_gen) || matches_any(e_globs, rel_gen + "/"))) {
                    it.disable_recursion_pending();
                    ++it;
                    continue;
                }
                if (glob.is_match(std::string_view(rel_gen))) {
                    fs::path pp = entry.path() / "pyproject.toml";
                    if (fs::exists(pp, entry_ec) && fs::is_regular_file(pp, entry_ec)) {
                        add_package(entry.path(), entry.path() == ws_root, pattern);
                    }
                }
                ++it;
            }
        }
    }

    // Убеждаемся, что текущий проект (или корень с [project]) представлен как пакет.
    if (ws_toml.project.has_value()) {
        PackageName root_pkg = ws_toml.project->name.as_package_name();
        if (packages.find(root_pkg) == packages.end()) {
            bool excluded = explicit_member_dir.has_value() && (*explicit_member_dir != ws_root);
            if (!excluded) {
                PackageMember root_member;
                root_member.root_dir = ws_root;
                root_member.pyproject_toml = ws_toml;
                root_member.metadata = ws_toml.project;
                packages.emplace(std::move(root_pkg), std::move(root_member));
            }
        }
    }
    if (explicit_member_dir.has_value()) {
        PackageName cur_pkg = project_toml.project->name.as_package_name();
        if (packages.find(cur_pkg) == packages.end()) {
            PackageMember cur_member;
            cur_member.root_dir = *explicit_member_dir;
            cur_member.pyproject_toml = std::move(project_toml);
            cur_member.metadata = cur_member.pyproject_toml.project;
            packages.emplace(std::move(cur_pkg), std::move(cur_member));
        }
    }

    return Workspace(ws_root, std::move(ws_toml), std::move(packages));
}

} // namespace yv::workspace
