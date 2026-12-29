add_library(yv_environment_operations STATIC
    src/environment_ops.cpp
    src/sync_ops.cpp
)
target_include_directories(yv_environment_operations PUBLIC include)
target_link_libraries(yv_environment_operations PUBLIC
    yv_audit
    yv_cache
    yv_command_support
    yv_configuration
    yv_dispatch
    yv_distribution
    yv_distribution_types
    yv_fs
    yv_install_operations
    yv_install_wheel
    yv_installer
    yv_lock
    yv_lock_operations
    yv_normalize
    yv_pep440
    yv_pep508
    yv_pypi_types
    yv_python_discovery
    yv_python_interpreter
    yv_resolve_operations
    yv_resolver
    yv_resolver_types
    yv_scripts
    yv_types
    yv_virtualenv
    yv_workspace
)
set_target_properties(yv_environment_operations PROPERTIES CXX_STANDARD 20)
