cmake_minimum_required(VERSION 3.24)
project(yv_python_discovery VERSION 0.14.0 LANGUAGES CXX)

add_library(yv_python_discovery STATIC
    src/venues.cpp
    src/discovery.cpp
)

target_include_directories(yv_python_discovery
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(yv_python_discovery PUBLIC cxx_std_20)

target_link_libraries(yv_python_discovery
    PUBLIC
        yv_cache
        yv_dirs
        yv_errors
        yv_fs
        yv_pep440
        yv_python_interpreter
        yv_python_managed
        yv_python_types
        yv_settings
        yv_static
        yv_unix
        yv_warnings
)
