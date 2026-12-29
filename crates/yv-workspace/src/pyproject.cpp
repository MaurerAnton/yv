// yv-workspace: разбор pyproject.toml (PEP 517, PEP 735, [tool.uv] / [tool.yv])
#include "yv/workspace/pyproject.hpp"

#include <fstream>
#include <sstream>

namespace yv::workspace {

namespace {

// Прочитать строковый массив из таблицы toml11.
std::vector<std::string> get_string_array(const ::toml::table& tbl, std::string_view key,
                                          const std::string& file_path) {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return {};
    if (!it->second.is_array()) {
        throw PyprojectTomlError(PyprojectTomlError::Kind::Toml,
                                 "Expected array of strings for `" + std::string(key) + "`",
                                 file_path);
    }
    std::vector<std::string> out;
    for (const auto& elem : it->second.as_array()) {
        if (!elem.is_string()) {
            throw PyprojectTomlError(PyprojectTomlError::Kind::Toml,
                                     "Expected string element in `" + std::string(key) + "`",
                                     file_path);
        }
        out.push_back(elem.as_string());
    }
    return out;
}

} // namespace

PyProjectToml PyProjectToml::from_toml_str(std::string_view raw, std::string_view path) {
    const std::string file_path(path);
    ::toml::value root;
    try {
        root = ::toml::parse_str(std::string(raw));
    } catch (const std::exception& e) {
        throw PyprojectTomlError(PyprojectTomlError::Kind::Toml,
                                 std::string("Failed to parse `pyproject.toml`: ") + e.what(),
                                 file_path);
    }
    if (!root.is_table()) {
        throw PyprojectTomlError(PyprojectTomlError::Kind::Toml,
                                 "`pyproject.toml` root must be a TOML table", file_path);
    }

    PyProjectToml pyproject;
    pyproject.raw_text = std::string(raw);
    const auto& tbl = root.as_table();

    // Определяем, объявляет ли манифест корень воркспейса ([tool.uv.workspace] / [tool.yv.workspace]).
    bool has_workspace_table = false;
    if (auto tool_it = tbl.find("tool"); tool_it != tbl.end() && tool_it->second.is_table()) {
        const auto& tt = tool_it->second.as_table();
        for (const char* key : {"uv", "yv"}) {
            if (auto sub = tt.find(key); sub != tt.end() && sub->second.is_table()) {
                if (sub->second.as_table().contains("workspace")) {
                    has_workspace_table = true;
                    break;
                }
            }
        }
    }

    // [project]
    if (auto it = tbl.find("project"); it != tbl.end()) {
        pyproject.project = ProjectMetadata::from_toml_table(
            it->second, file_path, has_workspace_table);
    }

    // [build-system]
    if (auto it = tbl.find("build-system"); it != tbl.end()) {
        if (!it->second.is_table()) {
            throw PyprojectTomlError(PyprojectTomlError::Kind::Toml,
                                     "Expected `[build-system]` to be a table", file_path);
        }
        BuildSystem bs;
        const auto& bt = it->second.as_table();
        bs.requires_ = get_string_array(bt, "requires", file_path);
        if (auto bb = bt.find("build-backend"); bb != bt.end() && bb->second.is_string()) {
            bs.build_backend = bb->second.as_string();
        }
        if (auto bp = bt.find("backend-path"); bp != bt.end()) {
            bs.backend_path = get_string_array(bt, "backend-path", file_path);
        }
        pyproject.build_system = std::move(bs);
    }

    // [dependency-groups] (PEP 735)
    if (auto it = tbl.find("dependency-groups"); it != tbl.end() && it->second.is_table()) {
        yv::pypi::DependencyGroups groups;
        for (const auto& [grp_key, val] : it->second.as_table()) {
            GroupName gname = GroupName::parse(grp_key);
            std::vector<yv::pypi::DependencyGroupSpecifier> specs;
            if (val.is_array()) {
                for (const auto& elem : val.as_array()) {
                    if (elem.is_string()) {
                        specs.push_back(
                            yv::pypi::DependencyGroupSpecifier::requirement(elem.as_string()));
                    } else if (elem.is_table()) {
                        const auto& mt = elem.as_table();
                        if (auto inc = mt.find("include-group");
                            inc != mt.end() && inc->second.is_string()) {
                            specs.push_back(yv::pypi::DependencyGroupSpecifier::include(
                                inc->second.as_string()));
                        }
                    }
                }
            }
            groups.entries.emplace_back(std::move(gname), std::move(specs));
        }
        pyproject.dependency_groups = std::move(groups);
    }

    // [tool.uv] с фолбэком на [tool.yv]
    if (auto it = tbl.find("tool"); it != tbl.end() && it->second.is_table()) {
        const auto& tt = it->second.as_table();
        if (auto uv = tt.find("uv"); uv != tt.end() && uv->second.is_table()) {
            try {
                pyproject.tool_uv = ToolUv::from_toml_table(uv->second, "tool.uv");
            } catch (const SourceError& e) {
                throw PyprojectTomlError(PyprojectTomlError::Kind::Source, e.what(), file_path);
            }
        } else if (auto yv_it = tt.find("yv"); yv_it != tt.end() && yv_it->second.is_table()) {
            try {
                pyproject.tool_uv = ToolUv::from_toml_table(yv_it->second, "tool.yv");
            } catch (const SourceError& e) {
                throw PyprojectTomlError(PyprojectTomlError::Kind::Source, e.what(), file_path);
            }
        }
    }

    return pyproject;
}

PyProjectToml PyProjectToml::from_path(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        throw PyprojectTomlError(PyprojectTomlError::Kind::Io,
                                 "Failed to open `" + path.string() + "`",
                                 path.string());
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    return from_toml_str(oss.str(), path.string());
}

std::optional<PyProjectToml> PyProjectToml::try_from_path(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) {
        return std::nullopt;
    }
    return from_path(path);
}

bool PyProjectToml::is_workspace_root() const noexcept {
    return tool_uv.has_value() && tool_uv->workspace.has_value();
}

std::optional<DefaultGroups> PyProjectToml::configured_default_groups() const {
    if (tool_uv.has_value() && tool_uv->default_groups.has_value()) {
        return tool_uv->default_groups;
    }
    return std::nullopt;
}

DefaultGroups PyProjectToml::default_groups() const {
    if (auto cfg = configured_default_groups(); cfg.has_value()) {
        if (cfg->is_list()) {
            for (const auto& grp : cfg->groups()) {
                bool found = false;
                if (dependency_groups.has_value()) {
                    for (const auto& [k, _] : dependency_groups->entries) {
                        if (k == grp) {
                            found = true;
                            break;
                        }
                    }
                }
                if (!found) {
                    throw std::runtime_error(
                        "Default group `" + grp.as_str() +
                        "` (from `tool.uv.default-groups`) is not defined in the project's "
                        "`dependency-groups` table");
                }
            }
        }
        return *cfg;
    }
    return DefaultGroups::from_groups({GroupName::parse("dev")});
}

std::optional<bool> PyProjectToml::tool_uv_package() const {
    if (tool_uv.has_value()) return tool_uv->package;
    return std::nullopt;
}

bool PyProjectToml::is_package(bool require_build_system) const {
    if (auto explicit_pkg = tool_uv_package(); explicit_pkg.has_value()) {
        return *explicit_pkg;
    }
    if (!require_build_system) return true;
    return build_system.has_value() && build_system->build_backend.has_value();
}

bool PyProjectToml::has_scripts() const noexcept {
    if (!project.has_value()) return false;
    return !project->scripts.empty() || !project->gui_scripts.empty() ||
           !project->entry_points.empty();
}

bool PyProjectToml::is_managed() const noexcept {
    if (tool_uv.has_value() && tool_uv->managed.has_value()) {
        return *tool_uv->managed;
    }
    return true;
}

const std::optional<WorkspaceConfig>& PyProjectToml::workspace_config() const noexcept {
    static const std::optional<WorkspaceConfig> none;
    return tool_uv.has_value() ? tool_uv->workspace : none;
}

std::optional<std::string> PyProjectToml::requires_python() const {
    if (project.has_value()) return project->requires_python;
    return std::nullopt;
}

std::optional<VersionSpecifiers> PyProjectToml::parsed_requires_python() const {
    if (project.has_value()) return project->parsed_requires_python();
    return std::nullopt;
}

} // namespace yv::workspace
