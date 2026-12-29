add_library(yv_python_commands STATIC
    src/python_commands.cpp
)
target_include_directories(yv_python_commands PUBLIC include)
target_link_libraries(yv_python_commands PUBLIC
    yv_cli
    yv_command_support
    yv_dirs
    yv_fs
    yv_python
    yv_python_discovery
    yv_python_interpreter
    yv_python_managed
    yv_python_types
    yv_shell
    yv_tool
    nlohmann_json::nlohmann_json
)
set_target_properties(yv_python_commands PROPERTIES CXX_STANDARD 20)
