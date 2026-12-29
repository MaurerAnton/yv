cmake_minimum_required(VERSION 3.24)

add_library(yv_python_types STATIC
    src/implementation.cpp
    src/version.cpp
    src/installation_key.cpp
    src/download_request.cpp
    src/request.cpp
    src/version_file.cpp
    src/misc.cpp
)

target_include_directories(yv_python_types
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(yv_python_types PUBLIC cxx_std_20)

target_link_libraries(yv_python_types
    PUBLIC
        yv_pep440
        yv_platform
        yv_cache_key
        yv_fs
        yv_static
)
