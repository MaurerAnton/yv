add_library(yv_dispatch STATIC
    src/dispatch.cpp
)
target_include_directories(yv_dispatch PUBLIC include)
target_link_libraries(yv_dispatch PUBLIC
    yv_build_backend
    yv_build_frontend
    yv_cache
    yv_client
    yv_configuration
    yv_distribution
    yv_distribution_types
    yv_fs
    yv_git
    yv_install_wheel
    yv_installer
    yv_normalize
    yv_pep440
    yv_pep508
    yv_platform_tags
    yv_pypi_types
    yv_python_interpreter
    yv_resolver
    yv_resolver_types
    yv_types
    yv_virtualenv
    yv_workspace
)
set_target_properties(yv_dispatch PROPERTIES CXX_STANDARD 20)
