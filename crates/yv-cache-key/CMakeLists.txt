cmake_minimum_required(VERSION 3.20)
project(yv_cache_key VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_cache_key STATIC
    src/cache_key.cpp
)
target_include_directories(yv_cache_key PUBLIC include)
target_link_libraries(yv_cache_key PUBLIC
    yv_static
    yv_redacted
)
target_compile_features(yv_cache_key PUBLIC cxx_std_20)
