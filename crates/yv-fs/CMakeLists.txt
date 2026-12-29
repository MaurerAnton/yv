cmake_minimum_required(VERSION 3.20)
project(yv_fs VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

add_library(yv_fs STATIC
    src/fs.cpp
)
target_include_directories(yv_fs PUBLIC include)
target_link_libraries(yv_fs PUBLIC yv_static Threads::Threads)
target_compile_features(yv_fs PUBLIC cxx_std_20)
