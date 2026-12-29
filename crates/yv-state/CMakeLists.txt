cmake_minimum_required(VERSION 3.20)
project(yv_state VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_state STATIC src/state.cpp)
target_include_directories(yv_state PUBLIC include)
target_link_libraries(yv_state PUBLIC yv_dirs)
target_compile_features(yv_state PUBLIC cxx_std_20)
