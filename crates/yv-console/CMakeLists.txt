cmake_minimum_required(VERSION 3.16)
project(yv_console VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_console STATIC
    src/console.cpp
)

target_include_directories(yv_console PUBLIC include)
target_compile_features(yv_console PUBLIC cxx_std_20)
