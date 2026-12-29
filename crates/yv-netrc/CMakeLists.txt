cmake_minimum_required(VERSION 3.20)
project(yv_netrc VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_netrc STATIC
    src/netrc.cpp
)
target_include_directories(yv_netrc PUBLIC include)
target_compile_features(yv_netrc PUBLIC cxx_std_20)
