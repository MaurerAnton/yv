cmake_minimum_required(VERSION 3.20)
project(yv_settings VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_settings STATIC
    src/combine.cpp
    src/combine_sections.cpp
    src/options_parse.cpp
    src/options_parse_pip.cpp
    src/options_parse_sections.cpp
    src/options_merge.cpp
    src/options_resolved.cpp
    src/options_env.cpp
    src/options_discover.cpp
    src/settings.cpp
)

target_include_directories(yv_settings PUBLIC include)

target_link_libraries(yv_settings PUBLIC
    yv_cache_info
    yv_client
    yv_configuration
    yv_dirs
    yv_distribution_types
    yv_flags
    yv_fs
    yv_install_wheel
    yv_macros
    yv_normalize
    yv_options_metadata
    yv_pep440
    yv_pep508
    yv_preview
    yv_pypi_types
    yv_python_types
    yv_redacted
    yv_static
    yv_torch
    yv_version
    yv_warnings
    yv_workspace
    toml11::toml11
)

target_compile_features(yv_settings PUBLIC cxx_std_20)
