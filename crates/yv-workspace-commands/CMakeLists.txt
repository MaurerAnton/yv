add_library(yv_workspace_commands STATIC
    src/workspace_commands.cpp
)
target_include_directories(yv_workspace_commands PUBLIC include)
target_link_libraries(yv_workspace_commands PUBLIC
    yv_cli
    yv_command_support
    yv_fs
    yv_workspace
    nlohmann_json::nlohmann_json
)
set_target_properties(yv_workspace_commands PROPERTIES CXX_STANDARD 20)
