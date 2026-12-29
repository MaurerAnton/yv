add_library(yv_pip_commands STATIC
    src/pip_install_sync.cpp
    src/pip_inspect.cpp
)
target_include_directories(yv_pip_commands PUBLIC include)
target_link_libraries(yv_pip_commands PUBLIC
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
    yv_install_operations
    yv_install_wheel
    yv_installer
    yv_lock
    yv_normalize
    yv_pep440
    yv_pep508
    yv_platform_tags
    yv_pypi_types
    yv_python_discovery
    yv_python_interpreter
    yv_requirements
    yv_requirements_txt
    yv_resolve_operations
    yv_resolver
    yv_resolver_types
    yv_types
    yv_workspace
    nlohmann_json::nlohmann_json
)
set_target_properties(yv_pip_commands PROPERTIES CXX_STANDARD 20)
