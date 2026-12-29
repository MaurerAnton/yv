// yv-workspace: методы участника воркспейса PackageMember
#include "yv/workspace/workspace.hpp"

namespace yv::workspace {

// ============================================================================
// PackageMember
// ============================================================================

const ProjectMetadata& PackageMember::project_metadata() const {
    if (!metadata.has_value()) {
        throw WorkspaceError(WorkspaceError::Kind::MissingProject,
                             "No `project` table found in: " + root_dir.string(),
                             root_dir);
    }
    return *metadata;
}

ProjectName PackageMember::project_name() const {
    return project_metadata().name;
}

PackageName PackageMember::package_name() const {
    return project_metadata().name.as_package_name();
}

std::optional<std::string> PackageMember::requires_python() const {
    return pyproject_toml.requires_python();
}

} // namespace yv::workspace
