cmake_minimum_required(VERSION 3.20)
project(yv_redacted VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_redacted STATIC
    src/redacted.cpp
)
target_include_directories(yv_redacted PUBLIC include)
target_compile_features(yv_redacted PUBLIC cxx_std_20)
