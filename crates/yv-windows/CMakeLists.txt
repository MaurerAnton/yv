cmake_minimum_required(VERSION 3.20)
project(yv_windows VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_windows STATIC
    src/windows.cpp
)
target_include_directories(yv_windows PUBLIC include)
target_compile_features(yv_windows PUBLIC cxx_std_20)
