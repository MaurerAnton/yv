add_executable(yv
    src/main.cpp
    src/commands/venv.cpp
    src/commands/cache.cpp
    src/commands/auth.cpp
    src/commands/self_and_help.cpp
)

target_include_directories(yv PRIVATE include src)
target_link_libraries(yv PRIVATE
    yv_auth
    yv_bin_install
    yv_build_commands
    yv_cache
    yv_cli
    yv_command_support
    yv_pip_commands
    yv_project_commands
    yv_publish_commands
    yv_python_commands
    yv_python_discovery
    yv_python_interpreter
    yv_tool_commands
    yv_unix
    yv_version
    yv_virtualenv
    yv_workspace_commands
)
set_target_properties(yv PROPERTIES
    CXX_STANDARD 20
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)
