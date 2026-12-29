add_library(yv_resolver_types STATIC
    src/pubgrub_package.cpp
    src/version_map.cpp
    src/manifest.cpp
    src/resolution_graph.cpp
)
target_include_directories(yv_resolver_types PUBLIC include)
target_link_libraries(yv_resolver_types PUBLIC
    nlohmann_json::nlohmann_json
    yv_configuration
    yv_distribution_types
    yv_metadata
    yv_normalize
    yv_once_map
    yv_pep440
    yv_pep508
    yv_platform_tags
    yv_pypi_types
    yv_torch
)
set_target_properties(yv_resolver_types PROPERTIES CXX_STANDARD 20)
