# yv-distribution: загрузка, кэширование, проверка хэшей и сборка дистрибутивов (порт uv-distribution 0.14.0)

add_library(yv_distribution STATIC
    src/source_dist_metadata.cpp
    src/source_dist.cpp
    src/registry_wheel.cpp
    src/registry_wheel_unpack.cpp
    src/database.cpp
    src/database_wheel.cpp
    src/database_compat.cpp
    src/distribution.cpp
)

target_include_directories(yv_distribution PUBLIC include)

target_link_libraries(yv_distribution
    PUBLIC
        yv_auth
        yv_build_backend
        yv_cache
        yv_cache_info
        yv_cache_key
        yv_client
        yv_configuration
        yv_distribution_filename
        yv_distribution_types
        yv_errors
        yv_extract
        yv_fastid
        yv_flags
        yv_fs
        yv_git
        yv_git_types
        yv_install_wheel
        yv_metadata
        yv_normalize
        yv_pep440
        yv_pep508
        yv_platform_tags
        yv_preview
        yv_pypi_types
        yv_python_types
        yv_redacted
        yv_resolver_types
        yv_static
        yv_threads
        yv_torch
        yv_unix
        yv_warnings
        toml11::toml11
        nlohmann_json::nlohmann_json
)

target_compile_features(yv_distribution PUBLIC cxx_std_20)
set_target_properties(yv_distribution PROPERTIES CXX_STANDARD 20)
