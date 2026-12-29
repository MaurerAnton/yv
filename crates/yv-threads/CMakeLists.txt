cmake_minimum_required(VERSION 3.20)
project(yv_threads VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

add_library(yv_threads STATIC
    src/threads.cpp
)
target_include_directories(yv_threads PUBLIC include)
target_link_libraries(yv_threads PUBLIC Threads::Threads)
target_compile_features(yv_threads PUBLIC cxx_std_20)
