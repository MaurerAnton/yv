add_library(yv_pypi_types STATIC
    src/pypi_types.cpp
    src/hash.cpp
    src/metadata.cpp
    src/metadata_toml.cpp
    src/simple_json.cpp
    src/direct_url.cpp
    src/parsed_url.cpp
    src/conflicts.cpp
)
target_include_directories(yv_pypi_types PUBLIC include)
target_link_libraries(yv_pypi_types PUBLIC
    yv_cache_key
    yv_distribution_filename
    yv_git_types
    yv_normalize
    yv_pep440
    yv_pep508
    yv_redacted
    yv_small_str
    OpenSSL::Crypto
    nlohmann_json::nlohmann_json
    toml11::toml11
)
set_target_properties(yv_pypi_types PROPERTIES CXX_STANDARD 20)
