cmake_minimum_required(VERSION 3.20)
project(yv_static VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_static STATIC
    src/static.cpp
)
target_include_directories(yv_static PUBLIC include)
target_compile_features(yv_static PUBLIC cxx_std_20)
