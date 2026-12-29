# yv-client: HTTP-клиент, Simple API (PEP 503/691/658/714), HTTP-кэш, retry, TLS и FlatIndex

add_library(yv_client STATIC
    src/http_cache.cpp
    src/retry.cpp
    src/tls.cpp
    src/html.cpp
    src/linehaul.cpp
    src/registry_client.cpp
    src/flat_index.cpp
    src/cached_client.cpp
)

target_include_directories(yv_client PUBLIC include)

target_link_libraries(yv_client
    PUBLIC
        yv_auth
        yv_cache
        yv_cache_key
        yv_configuration
        yv_distribution_filename
        yv_distribution_types
        yv_errors
        yv_extract
        yv_fastid
        yv_fs
        yv_git
        yv_metadata
        yv_normalize
        yv_once_map
        yv_pep440
        yv_pep508
        yv_platform
        yv_platform_tags
        yv_preview
        yv_pypi_types
        yv_redacted
        yv_small_str
        yv_static
        yv_threads
        yv_torch
        yv_version
        yv_warnings
        CURL::libcurl
        nlohmann_json::nlohmann_json
        httplib::httplib
)

target_compile_features(yv_client PUBLIC cxx_std_20)
set_target_properties(yv_client PROPERTIES CXX_STANDARD 20)
