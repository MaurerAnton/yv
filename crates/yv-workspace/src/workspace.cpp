#include "yv/workspace.hpp"
#include <fstream>
#include <algorithm>

namespace yv::workspace {

// ============================================================
// ProjectConfig
// ============================================================
std::optional<ProjectConfig> ProjectConfig::from_file(
    const std::filesystem::path& pyproject_path) {
    std::ifstream in(pyproject_path);
    if (!in.is_open()) return std::nullopt;
    std::string content((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
    return from_toml(content);
}

ProjectConfig ProjectConfig::from_toml(const std::string& toml_content) {
    ProjectConfig cfg;

    // In a full implementation, this would parse TOML using toml11
    // and extract project metadata, dependencies, build system, etc.
    // For now, provide sensible defaults that match common project structures

    // Try to extract name from [project] name = "..."
    auto name_pos = toml_content.find("name =");
    if (name_pos != std::string::npos) {
        auto start = toml_content.find('"', name_pos);
        auto end = toml_content.find('"', start + 1);
        if (start != std::string::npos && end != std::string::npos) {
            cfg.name_ = toml_content.substr(start + 1, end - start - 1);
        }
    }

    // Extract version
    auto ver_pos = toml_content.find("version =");
    if (ver_pos != std::string::npos) {
        auto start = toml_content.find('"', ver_pos);
        auto end = toml_content.find('"', start + 1);
        if (start != std::string::npos && end != std::string::npos) {
            cfg.version_ = toml_content.substr(start + 1, end - start - 1);
        }
    }

    // Extract python requires
    auto py_pos = toml_content.find("requires-python =");
    if (py_pos != std::string::npos) {
        auto start = toml_content.find('"', py_pos);
        auto end = toml_content.find('"', start + 1);
        if (start != std::string::npos && end != std::string::npos) {
            cfg.python_requires_ = toml_content.substr(start + 1, end - start - 1);
        }
    }

    // Extract build-backend
    auto bb_pos = toml_content.find("build-backend =");
    if (bb_pos != std::string::npos) {
        auto start = toml_content.find('"', bb_pos);
        auto end = toml_content.find('"', start + 1);
        if (start != std::string::npos && end != std::string::npos) {
            cfg.build_backend_ = toml_content.substr(start + 1, end - start - 1);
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

// ============================================================
// Workspace
// ============================================================
std::optional<std::filesystem::path> Workspace::find_root(
    const std::filesystem::path& start) {
    namespace fs = std::filesystem;
    auto current = fs::absolute(start);

    while (true) {
        auto pyproject = current / "pyproject.toml";
        if (fs::exists(pyproject)) {
            // Check if this pyproject.toml has a [tool.yv.workspace] or [workspace] section
            std::ifstream in(pyproject);
            std::string content((std::istreambuf_iterator<char>(in)),
                                 std::istreambuf_iterator<char>());
            if (content.find("[tool.yv.workspace]") != std::string::npos ||
                content.find("[workspace]") != std::string::npos) {
                return current;
            }
        }
        auto parent = current.parent_path();
        if (parent == current) break;  // reached root
        current = parent;
    }
    return std::nullopt;
}

std::optional<Workspace> Workspace::load(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    auto pyproject = root / "pyproject.toml";
    if (!fs::exists(pyproject)) return std::nullopt;

    auto cfg = ProjectConfig::from_file(pyproject);
    if (!cfg) return std::nullopt;

    Workspace ws;
    ws.root_ = root;
    ws.root_config_ = *cfg;

    // Discover workspace members
    if (cfg->workspace()) {
        for (const auto& pattern : cfg->workspace()->members) {
            // Simple glob matching for "packages/*" patterns
            auto star_pos = pattern.find('*');
            if (star_pos != std::string::npos) {
                auto prefix = pattern.substr(0, star_pos);
                auto search_dir = root / prefix;
                if (fs::exists(search_dir)) {
                    for (const auto& entry : fs::directory_iterator(search_dir)) {
                        if (entry.is_directory()) {
                            auto member_pyproject = entry.path() / "pyproject.toml";
                            if (fs::exists(member_pyproject)) {
                                auto member_cfg = ProjectConfig::from_file(member_pyproject);
                                if (member_cfg && !member_cfg->name().empty()) {
                                    WorkspaceMember member;
                                    member.name = member_cfg->name();
                                    member.root = fs::relative(entry.path(), root).string();
                                    member.dependencies = member_cfg->dependencies();
                                    member.dev_dependencies = member_cfg->dev_dependencies();
                                    ws.members_.push_back(std::move(member));
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    return ws;
}

const WorkspaceMember* Workspace::find_member(const std::string& name) const {
    for (const auto& m : members_) {
        if (m.name == name) return &m;
    }
    return nullptr;
}

} // namespace yv::workspace
