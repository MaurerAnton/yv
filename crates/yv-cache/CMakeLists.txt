cmake_minimum_required(VERSION 3.20)
project(yv_cache VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_cache INTERFACE)
target_include_directories(yv_cache INTERFACE include)
target_link_libraries(yv_cache INTERFACE
    yv_cache_info
    yv_cache_key
    yv_static
)
