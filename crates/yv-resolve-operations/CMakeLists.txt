add_library(yv_resolve_operations STATIC
    src/catalog.cpp
    src/resolve_ops.cpp
)
target_include_directories(yv_resolve_operations PUBLIC include)
target_link_libraries(yv_resolve_operations PUBLIC
    yv_cache
    yv_client
    yv_command_support
    yv_configuration
    yv_dispatch
    yv_distribution
    yv_distribution_filename
    yv_distribution_types
    yv_fs
    yv_lock
    yv_normalize
    yv_pep440
    yv_pep508
    yv_platform_tags
    yv_pypi_types
    yv_python_interpreter
    yv_resolver
    yv_resolver_types
    yv_types
    yv_workspace
)
set_target_properties(yv_resolve_operations PROPERTIES CXX_STANDARD 20)
