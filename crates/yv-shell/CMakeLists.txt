cmake_minimum_required(VERSION 3.20)
project(yv_shell VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_shell STATIC src/shell.cpp)
target_include_directories(yv_shell PUBLIC include)
target_link_libraries(yv_shell PUBLIC yv_static)
target_compile_features(yv_shell PUBLIC cxx_std_20)
