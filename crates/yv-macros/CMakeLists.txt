cmake_minimum_required(VERSION 3.20)
project(yv_macros VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_macros INTERFACE)
target_include_directories(yv_macros INTERFACE include)
target_compile_features(yv_macros INTERFACE cxx_std_20)
