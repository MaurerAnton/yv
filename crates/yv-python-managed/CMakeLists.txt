cmake_minimum_required(VERSION 3.24)
project(yv_python_managed VERSION 0.14.0 LANGUAGES CXX)

add_library(yv_python_managed STATIC
    src/managed.cpp
    src/downloads.cpp
)

target_include_directories(yv_python_managed
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(yv_python_managed PUBLIC cxx_std_20)

target_link_libraries(yv_python_managed
    PUBLIC
        yv_cache
        yv_cache_key
        yv_dirs
        yv_extract
        yv_fs
        yv_platform
        yv_python_interpreter
        yv_python_types
        yv_state
        yv_static
        yv_unix
        yv_warnings
        CURL::libcurl
        nlohmann_json::nlohmann_json
)
