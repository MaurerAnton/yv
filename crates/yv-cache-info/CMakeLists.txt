cmake_minimum_required(VERSION 3.20)
project(yv_cache_info VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_cache_info STATIC
    src/cache_info.cpp
)
target_include_directories(yv_cache_info PUBLIC include)
target_link_libraries(yv_cache_info PUBLIC
    yv_cache_key
    yv_static
    nlohmann_json::nlohmann_json
    toml11::toml11
)
target_compile_features(yv_cache_info PUBLIC cxx_std_20)
