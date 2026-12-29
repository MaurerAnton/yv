cmake_minimum_required(VERSION 3.20)
project(yv_errors VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_errors STATIC
    src/errors.cpp
)
target_include_directories(yv_errors PUBLIC include)
target_link_libraries(yv_errors PUBLIC spdlog::spdlog yv_static)
target_compile_features(yv_errors PUBLIC cxx_std_20)
