add_library(yv_tool STATIC
    src/tool_entrypoint.cpp
    src/tool_receipt.cpp
    src/installed_tools.cpp
    src/shell_path.cpp
    src/tool.cpp
)
target_include_directories(yv_tool PUBLIC include)
target_compile_features(yv_tool PUBLIC cxx_std_20)
target_link_libraries(yv_tool PUBLIC
    yv_cache
    yv_configuration
    yv_dirs
    yv_distribution_types
    yv_fs
    yv_install_wheel
    yv_normalize
    yv_pep440
    yv_pep508
    yv_pypi_types
    yv_python_interpreter
    yv_python_types
    yv_shell
    yv_state
    yv_static
    yv_virtualenv
    yv_warnings
    toml11::toml11
)
