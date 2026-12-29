cmake_minimum_required(VERSION 3.20)
project(yv_warnings VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_warnings STATIC
    src/warnings.cpp
)

target_include_directories(yv_warnings PUBLIC include)
target_link_libraries(yv_warnings PUBLIC yv_errors)
target_compile_features(yv_warnings PUBLIC cxx_std_20)
