cmake_minimum_required(VERSION 3.20)
project(yv_dirs VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_dirs STATIC src/dirs.cpp)
target_include_directories(yv_dirs PUBLIC include)
target_link_libraries(yv_dirs PUBLIC yv_static)
target_compile_features(yv_dirs PUBLIC cxx_std_20)
