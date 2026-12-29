add_library(yv_build_commands STATIC
    src/build_commands.cpp
)
target_include_directories(yv_build_commands PUBLIC include)
target_link_libraries(yv_build_commands PUBLIC
    yv_build_backend
    yv_build_frontend
    yv_cache
    yv_cli
    yv_client
    yv_command_support
    yv_configuration
    yv_dirs
    yv_dispatch
    yv_distribution_types
    yv_fs
    yv_python_discovery
    yv_python_interpreter
    yv_types
    yv_workspace
)
set_target_properties(yv_build_commands PROPERTIES CXX_STANDARD 20)
