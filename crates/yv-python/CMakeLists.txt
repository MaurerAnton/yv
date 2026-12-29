cmake_minimum_required(VERSION 3.24)
project(yv_python VERSION 0.14.0 LANGUAGES CXX)

add_library(yv_python STATIC
    src/python.cpp
    src/bridge.cpp
)

target_include_directories(yv_python
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(yv_python PUBLIC cxx_std_20)

target_link_libraries(yv_python
    PUBLIC
        yv_pep440
        yv_python_types
        yv_python_interpreter
        yv_python_managed
        yv_python_discovery
)
