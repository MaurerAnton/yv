cmake_minimum_required(VERSION 3.20)
project(yv_configuration VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_configuration STATIC
    src/enums.cpp
    src/options.cpp
    src/env_file.cpp
    src/groups_extras.cpp
    src/dependency_groups.cpp
    src/target_triple.cpp
    src/target_triple_platform.cpp
    src/modifiers.cpp
)

target_include_directories(yv_configuration PUBLIC include)

target_link_libraries(yv_configuration PUBLIC
    yv_auth
    yv_cache
    yv_cache_info
    yv_distribution_types
    yv_fs
    yv_git
    yv_normalize
    yv_pep440
    yv_pep508
    yv_platform_tags
    yv_preview
    yv_pypi_types
    yv_redacted
    yv_static
    yv_warnings
)

target_compile_features(yv_configuration PUBLIC cxx_std_20)
