cmake_minimum_required(VERSION 3.20)
project(yv_globfilter VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_globfilter STATIC src/globfilter.cpp)
target_include_directories(yv_globfilter PUBLIC include)
target_compile_features(yv_globfilter PUBLIC cxx_std_20)
