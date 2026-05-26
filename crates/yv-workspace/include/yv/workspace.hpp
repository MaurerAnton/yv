#pragma once
// yv-workspace: Workspace/project configuration
// C++20 translation of uv-workspace from uv

#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <filesystem>

#include "yv/pep440.hpp"
#include "yv/pep508.hpp"

namespace yv::workspace {

/// A member package in a workspace
struct WorkspaceMember {
    std::string name;
    std::string root;  // relative path from workspace root
    std::vector<std::string> dependencies;
    std::vector<std::string> dev_dependencies;
    std::vector<std::string> optional_dependencies;

    bool operator==(const WorkspaceMember&) const = default;
};

/// Workspace-specific configuration
struct WorkspaceConfig {
    std::vector<std::string> members;       // glob patterns for members
    std::vector<std::string> exclude;       // glob patterns to exclude
};

/// Project configuration parsed from pyproject.toml
class ProjectConfig {
public:
    ProjectConfig() = default;

    static std::optional<ProjectConfig> from_file(const std::filesystem::path& pyproject_path);
    static ProjectConfig from_toml(const std::string& toml_content);

    // Project metadata
    const std::string& name() const { return name_; }
    const std::string& version() const { return version_; }
    const std::string& description() const { return description_; }
    const std::string& python_requires() const { return python_requires_; }
    const std::string& readme() const { return readme_; }

    // Dependencies
    const std::vector<std::string>& dependencies() const { return deps_; }
    const std::vector<std::string>& dev_dependencies() const { return dev_deps_; }
    const std::vector<std::string>& optional_dependencies(const std::string& group) const;

    // Build system
    const std::string& build_backend() const { return build_backend_; }
    const std::vector<std::string>& build_requires() const { return build_requires_; }

    // Scripts/entry points
    const std::vector<std::pair<std::string, std::string>>& scripts() const { return scripts_; }

    // Workspace
    bool is_workspace_root() const { return workspace_.has_value(); }
    const std::optional<WorkspaceConfig>& workspace() const { return workspace_; }

    // Tool-specific settings (yv section in pyproject.toml)
    const std::optional<std::string>& tool_yv_source() const { return tool_yv_source_; }

private:
    std::string name_;
    std::string version_;
    std::string description_;
    std::string python_requires_{">=3.8"};
    std::string readme_{"README.md"};
    std::vector<std::string> deps_;
    std::vector<std::string> dev_deps_;
    std::unordered_map<std::string, std::vector<std::string>> optional_deps_;
    std::string build_backend_{"hatchling.build"};
    std::vector<std::string> build_requires_{"hatchling"};
    std::vector<std::pair<std::string, std::string>> scripts_;
    std::optional<WorkspaceConfig> workspace_;
    std::optional<std::string> tool_yv_source_;
};

/// Workspace manager — discovers and manages workspace members
class Workspace {
public:
    Workspace() = default;

    /// Discover the workspace root from a given directory
    static std::optional<std::filesystem::path> find_root(const std::filesystem::path& start);

    /// Load a workspace from a root directory
    static std::optional<Workspace> load(const std::filesystem::path& root);

    /// Get the root directory
    const std::filesystem::path& root() const { return root_; }

    /// Get all workspace members
    const std::vector<WorkspaceMember>& members() const { return members_; }

    /// Get the root project config
    const ProjectConfig& root_config() const { return root_config_; }

    /// Find a member by name
    const WorkspaceMember* find_member(const std::string& name) const;

private:
    std::filesystem::path root_;
    ProjectConfig root_config_;
    std::vector<WorkspaceMember> members_;
};

} // namespace yv::workspace
