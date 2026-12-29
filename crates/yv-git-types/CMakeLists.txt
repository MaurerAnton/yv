cmake_minimum_required(VERSION 3.20)
project(yv_git_types VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_git_types STATIC
    src/git_types.cpp
)
target_include_directories(yv_git_types PUBLIC include)
target_link_libraries(yv_git_types PUBLIC
    yv_redacted
    yv_cache_key
)
target_compile_features(yv_git_types PUBLIC cxx_std_20)
