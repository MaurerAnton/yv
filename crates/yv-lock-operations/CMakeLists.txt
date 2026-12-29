add_library(yv_lock_operations STATIC
    src/build_lock.cpp
    src/lock_ops.cpp
)
target_include_directories(yv_lock_operations PUBLIC include)
target_link_libraries(yv_lock_operations PUBLIC
    yv_cache
    yv_command_support
    yv_configuration
    yv_dispatch
    yv_distribution
    yv_distribution_types
    yv_fs
    yv_lock
    yv_normalize
    yv_pep440
    yv_pep508
    yv_pypi_types
    yv_python_interpreter
    yv_resolve_operations
    yv_resolver
    yv_resolver_types
    yv_scripts
    yv_workspace
)
set_target_properties(yv_lock_operations PROPERTIES CXX_STANDARD 20)
