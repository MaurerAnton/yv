cmake_minimum_required(VERSION 3.20)
project(yv_configuration VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_configuration INTERFACE)
target_include_directories(yv_configuration INTERFACE include)
target_link_libraries(yv_configuration INTERFACE yv_static yv_cache_key)
