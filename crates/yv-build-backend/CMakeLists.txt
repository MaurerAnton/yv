add_library(yv_build_backend STATIC
    src/settings.cpp
    src/crypto.cpp
    src/archive_writer.cpp
    src/metadata_parse.cpp
    src/metadata.cpp
    src/wheel_discover.cpp
    src/wheel.cpp
    src/source_dist.cpp
)
target_include_directories(yv_build_backend PUBLIC include)
target_compile_features(yv_build_backend PUBLIC cxx_std_20)
target_link_libraries(yv_build_backend PUBLIC
    yv_distribution_filename
    yv_errors
    yv_fs
    yv_globfilter
    yv_macros
    yv_normalize
    yv_options_metadata
    yv_pep440
    yv_platform_tags
    yv_preview
    yv_pypi_types
    yv_toml
    yv_version
    yv_warnings
    ZLIB::ZLIB
    OpenSSL::Crypto
    toml11::toml11
)
set_target_properties(yv_build_backend PROPERTIES CXX_STANDARD 20)
