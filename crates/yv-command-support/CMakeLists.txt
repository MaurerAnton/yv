add_library(yv_command_support STATIC src/command_support.cpp)
target_include_directories(yv_command_support PUBLIC include)
target_link_libraries(yv_command_support PUBLIC
    yv_console
    yv_errors
    yv_fs
    yv_redacted
    yv_shell
    yv_static
    yv_warnings
)
set_target_properties(yv_command_support PROPERTIES CXX_STANDARD 20)
