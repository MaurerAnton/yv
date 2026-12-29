add_library(yv_project_commands STATIC
    src/init_add_remove.cpp
    src/lock_sync_run.cpp
    src/tree_export_audit.cpp
)
target_include_directories(yv_project_commands PUBLIC include)
target_link_libraries(yv_project_commands PUBLIC
    yv_audit
    yv_audit_operations
    yv_bin_install
    yv_cache
    yv_cli
    yv_client
    yv_command_support
    yv_configuration
    yv_dirs
    yv_dispatch
    yv_distribution
    yv_distribution_types
    yv_environment_operations
    yv_fs
    yv_git
    yv_install_operations
    yv_installer
    yv_lock
    yv_lock_operations
    yv_normalize
    yv_pep440
    yv_pep508
    yv_project_edit
    yv_python_discovery
    yv_python_interpreter
    yv_requirements
    yv_resolve_operations
    yv_resolver
    yv_resolver_types
    yv_scripts
    yv_types
    yv_unix
    yv_version
    yv_virtualenv
    yv_workspace
    nlohmann_json::nlohmann_json
)
set_target_properties(yv_project_commands PROPERTIES CXX_STANDARD 20)
