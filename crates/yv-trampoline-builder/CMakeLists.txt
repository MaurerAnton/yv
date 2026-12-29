cmake_minimum_required(VERSION 3.20)
project(yv_trampoline_builder VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_trampoline_builder STATIC src/trampoline_builder.cpp)
target_include_directories(yv_trampoline_builder PUBLIC include)
target_link_libraries(yv_trampoline_builder PUBLIC yv_fs yv_trampoline)
target_compile_features(yv_trampoline_builder PUBLIC cxx_std_20)
