cmake_minimum_required(VERSION 3.24)
project(yv_python_interpreter VERSION 0.14.0 LANGUAGES CXX)

add_library(yv_python_interpreter STATIC
    src/interpreter.cpp
    src/query.cpp
    src/virtualenv_scheme.cpp
)

target_include_directories(yv_python_interpreter
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(yv_python_interpreter PUBLIC cxx_std_20)

target_link_libraries(yv_python_interpreter
    PUBLIC
        yv_cache
        yv_cache_info
        yv_cache_key
        yv_errors
        yv_fs
        yv_install_wheel
        yv_pep440
        yv_pep508
        yv_platform
        yv_platform_tags
        yv_preview
        yv_pypi_types
        yv_python_types
        yv_static
        yv_trampoline_builder
        yv_unix
        yv_warnings
        nlohmann_json::nlohmann_json
)
