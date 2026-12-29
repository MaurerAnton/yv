cmake_minimum_required(VERSION 3.20)
project(yv_trampoline VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_trampoline STATIC src/trampoline.cpp)
target_include_directories(yv_trampoline PUBLIC include)
target_compile_features(yv_trampoline PUBLIC cxx_std_20)
