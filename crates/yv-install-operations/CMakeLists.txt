add_library(yv_install_operations STATIC
    src/install_ops.cpp
)
target_include_directories(yv_install_operations PUBLIC include)
target_link_libraries(yv_install_operations PUBLIC
    yv_cache
    yv_command_support
    yv_configuration
    yv_dispatch
    yv_distribution
    yv_distribution_types
    yv_fs
    yv_install_wheel
    yv_installer
    yv_normalize
    yv_pep440
    yv_pypi_types
    yv_types
    nlohmann_json::nlohmann_json
)
set_target_properties(yv_install_operations PROPERTIES CXX_STANDARD 20)
