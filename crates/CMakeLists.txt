cmake_minimum_required(VERSION 3.20)
project(yv_crates VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Infrastructure crates (dependency order)
add_subdirectory(yv-static)
add_subdirectory(yv-cache-key)
add_subdirectory(yv-cache-info)
add_subdirectory(yv-cache)
add_subdirectory(yv-configuration)
add_subdirectory(yv-auth)
add_subdirectory(yv-fs)
