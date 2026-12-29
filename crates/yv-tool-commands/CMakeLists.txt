add_library(yv_tool_commands STATIC
    src/tool_commands.cpp
)
target_include_directories(yv_tool_commands PUBLIC include)
target_link_libraries(yv_tool_commands PUBLIC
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
    yv_normalize
    yv_pep508
    yv_python_discovery
    yv_python_interpreter
    yv_requirements
    yv_resolve_operations
    yv_resolver_types
    yv_tool
    yv_unix
    yv_virtualenv
)
set_target_properties(yv_tool_commands PROPERTIES CXX_STANDARD 20)
