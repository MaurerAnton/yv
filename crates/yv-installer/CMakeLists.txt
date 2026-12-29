add_library(yv_installer STATIC
    src/site_packages.cpp
    src/plan.cpp
    src/installer.cpp
)
target_include_directories(yv_installer PUBLIC include)
target_link_libraries(yv_installer PUBLIC
    yv_cache
    yv_cache_info
    yv_cache_key
    yv_configuration
    yv_distribution_filename
    yv_distribution_types
    yv_errors
    yv_fs
    yv_git_types
    yv_install_wheel
    yv_normalize
    yv_pep440
    yv_pep508
    yv_platform_tags
    yv_preview
    yv_pypi_types
    yv_python_interpreter
    yv_redacted
    yv_static
    yv_threads
    yv_types
    yv_unix
    yv_warnings
)
set_target_properties(yv_installer PROPERTIES CXX_STANDARD 20)
