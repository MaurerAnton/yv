add_library(yv_resolver STATIC
    src/pubgrub_term.cpp
    src/pubgrub_incompatibility.cpp
    src/pubgrub_solver.cpp
    src/universal_resolver.cpp
)
target_include_directories(yv_resolver PUBLIC include)
target_link_libraries(yv_resolver PUBLIC
    yv_resolver_types
    yv_cache
    yv_cache_key
    yv_configuration
    yv_distribution_filename
    yv_distribution_types
    yv_errors
    yv_fs
    yv_git
    yv_metadata
    yv_normalize
    yv_once_map
    yv_pep440
    yv_pep508
    yv_platform_tags
    yv_preview
    yv_pypi_types
    yv_redacted
    yv_static
    yv_torch
    yv_warnings
)
set_target_properties(yv_resolver PROPERTIES CXX_STANDARD 20)
