add_library(yv_lock STATIC
    src/model.cpp
    src/toml_parse.cpp
    src/toml_serialize.cpp
    src/operations.cpp
    src/queries.cpp
    src/export.cpp
    src/tree.cpp
)

target_include_directories(yv_lock
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(yv_lock PUBLIC cxx_std_20)

target_link_libraries(yv_lock
    PUBLIC
        yv_cache_key
        yv_configuration
        yv_distribution_filename
        yv_distribution_types
        yv_errors
        yv_fs
        yv_git_types
        yv_normalize
        yv_pep440
        yv_pep508
        yv_platform_tags
        yv_pypi_types
        yv_redacted
        yv_version
        toml11::toml11
        nlohmann_json::nlohmann_json
)
