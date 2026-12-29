add_library(yv_distribution_types STATIC
    src/id.cpp
    src/index.cpp
    src/file.cpp
    src/dist.cpp
    src/source_dist.cpp
    src/installed.cpp
    src/resolution.cpp
)
target_include_directories(yv_distribution_types PUBLIC include)
target_link_libraries(yv_distribution_types PUBLIC
    yv_auth
    yv_cache_info
    yv_cache_key
    yv_distribution_filename
    yv_errors
    yv_extract
    yv_fs
    yv_git_types
    yv_normalize
    yv_pep440
    yv_pep508
    yv_platform_tags
    yv_pypi_types
    yv_redacted
    yv_small_str
    yv_warnings
    nlohmann_json::nlohmann_json
)
set_target_properties(yv_distribution_types PROPERTIES CXX_STANDARD 20)
