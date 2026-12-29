cmake_minimum_required(VERSION 3.20)
project(yv_git VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_git STATIC
    src/git.cpp
    src/resolver.cpp
    src/source.cpp
    src/credentials.cpp
    src/rate_limit.cpp
)
target_include_directories(yv_git PUBLIC include)
target_link_libraries(yv_git PUBLIC
    yv_git_types
    yv_unix
    yv_fs
    yv_auth
    yv_redacted
    yv_cache_key
    yv_static
    yv_version
    yv_warnings
)
target_compile_features(yv_git PUBLIC cxx_std_20)
