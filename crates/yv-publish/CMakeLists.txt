add_library(yv_publish STATIC
    src/publish.cpp
    src/check_url.cpp
    src/http_client.cpp
    src/upload.cpp
)
target_include_directories(yv_publish PUBLIC include)
target_compile_features(yv_publish PUBLIC cxx_std_20)
target_link_libraries(yv_publish PUBLIC
    yv_auth
    yv_cache
    yv_configuration
    yv_distribution_filename
    yv_distribution_types
    yv_extract
    yv_fs
    yv_metadata
    yv_pypi_types
    yv_redacted
    yv_sigstore
    yv_static
    yv_warnings
    CURL::libcurl
    OpenSSL::Crypto
    nlohmann_json::nlohmann_json
)
