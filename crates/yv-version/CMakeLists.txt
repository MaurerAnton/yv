cmake_minimum_required(VERSION 3.20)
project(yv_version VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_version STATIC
    src/version.cpp
)
target_include_directories(yv_version PUBLIC include)
target_link_libraries(yv_version PUBLIC spdlog::spdlog)
target_compile_features(yv_version PUBLIC cxx_std_20)
