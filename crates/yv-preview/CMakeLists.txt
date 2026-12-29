cmake_minimum_required(VERSION 3.20)
project(yv_preview VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_preview STATIC src/preview.cpp)
target_include_directories(yv_preview PUBLIC include)
target_link_libraries(yv_preview PUBLIC yv_static yv_warnings)
target_compile_features(yv_preview PUBLIC cxx_std_20)
