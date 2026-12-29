cmake_minimum_required(VERSION 3.20)
project(yv_performance_memory_allocator VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_performance_memory_allocator STATIC
    src/performance_memory_allocator.cpp
)
target_include_directories(yv_performance_memory_allocator PUBLIC include)
target_compile_features(yv_performance_memory_allocator PUBLIC cxx_std_20)
