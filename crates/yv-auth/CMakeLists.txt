cmake_minimum_required(VERSION 3.20)
project(yv_auth VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_auth INTERFACE)
target_include_directories(yv_auth INTERFACE include)
target_link_libraries(yv_auth INTERFACE
    yv_static
    yv_cache_key
    yv_configuration
)
