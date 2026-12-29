add_library(yv_publish_commands STATIC
    src/publish_commands.cpp
)
target_include_directories(yv_publish_commands PUBLIC include)
target_link_libraries(yv_publish_commands PUBLIC
    yv_auth
    yv_cli
    yv_command_support
    yv_fs
    yv_globfilter
    yv_publish
    yv_workspace
)
set_target_properties(yv_publish_commands PROPERTIES CXX_STANDARD 20)
