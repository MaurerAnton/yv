// yv-workspace-commands: реализация команд `yv workspace dir`, `list`, `metadata`.

#include "yv/workspace_commands.hpp"

#include "yv/workspace.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <ostream>
#include <string>
#include <vector>

namespace yv::workspace_cmd {

namespace fs = std::filesystem;

namespace {

/// Вычислить стартовый каталог обнаружения с учётом `--project` / `-C`.
fs::path resolve_start_dir(const yv::cli::GlobalArgs& global, const fs::path& cwd) {
    if (global.project.has_value() && !global.project->empty()) {
        return global.project->is_absolute() ? *global.project : (cwd / *global.project);
    }
    if (global.directory.has_value() && !global.directory->empty()) {
        return global.directory->is_absolute() ? *global.directory : (cwd / *global.directory);
    }
    return cwd;
}

} // namespace

yv::command_support::ExitStatus workspace_dir(
    const yv::cli::WorkspaceDirArgs& /*args*/,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path start = resolve_start_dir(global, cwd);
        auto ws = yv::workspace::Workspace::discover(start);
        out << ws.root().string() << "\n";
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus workspace_list(
    const yv::cli::WorkspaceListArgs& /*args*/,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path start = resolve_start_dir(global, cwd);
        auto ws = yv::workspace::Workspace::discover(start);

        std::vector<std::string> names;
        names.reserve(ws.packages().size());
        for (const auto& [pkg_name, member] : ws.packages()) {
            (void)member;
            names.push_back(pkg_name.as_str());
        }
        std::sort(names.begin(), names.end());
        for (const auto& name : names) {
            out << name << "\n";
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus workspace_metadata(
    const yv::cli::WorkspaceMetadataArgs& /*args*/,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path start = resolve_start_dir(global, cwd);
        auto ws = yv::workspace::Workspace::discover(start);

        nlohmann::json root;
        root["schema"] = nlohmann::json{{"version", 1}};
        root["workspace_root"] = ws.root().string();

        nlohmann::json members = nlohmann::json::array();
        for (const auto& [pkg_name, member] : ws.packages()) {
            nlohmann::json m;
            m["name"] = pkg_name.as_str();
            m["path"] = member.root_dir.string();
            if (member.metadata.has_value() && member.metadata->version.has_value()) {
                m["version"] = *member.metadata->version;
            } else {
                m["version"] = nullptr;
            }

            nlohmann::json deps = nlohmann::json::array();
            nlohmann::json opt_deps = nlohmann::json::object();
            if (member.metadata.has_value()) {
                for (const auto& dep : member.metadata->dependencies) {
                    deps.push_back(dep);
                }
                for (const auto& [extra, edeps] : member.metadata->optional_dependencies) {
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& d : edeps) arr.push_back(d);
                    opt_deps[extra.as_str()] = std::move(arr);
                }
            }
            m["dependencies"] = std::move(deps);
            m["optional_dependencies"] = std::move(opt_deps);

            nlohmann::json groups = nlohmann::json::object();
            if (member.pyproject_toml.dependency_groups.has_value()) {
                for (const auto& [gname, specs] : member.pyproject_toml.dependency_groups->entries) {
                    nlohmann::json arr = nlohmann::json::array();
                    for (const auto& sp : specs) {
                        if (sp.kind == yv::pypi::DependencyGroupSpecifier::Kind::Requirement) {
                            arr.push_back(sp.requirement_str);
                        }
                    }
                    groups[gname.as_str()] = std::move(arr);
                }
            }
            m["dependency_groups"] = std::move(groups);
            members.push_back(std::move(m));
        }

        root["members"] = std::move(members);
        out << root.dump(2) << "\n";
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus run_workspace_command(
    const yv::cli::WorkspaceCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    return std::visit(
        [&](const auto& sub) -> yv::command_support::ExitStatus {
            using T = std::decay_t<decltype(sub)>;
            if constexpr (std::is_same_v<T, yv::cli::WorkspaceDirArgs>) {
                return workspace_dir(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::WorkspaceListArgs>) {
                return workspace_list(sub, global, cwd, printer, out, err);
            } else {
                return workspace_metadata(sub, global, cwd, printer, out, err);
            }
        },
        cmd);
}

} // namespace yv::workspace_cmd
