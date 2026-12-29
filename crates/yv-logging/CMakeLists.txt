cmake_minimum_required(VERSION 3.20)
project(yv_logging VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT TARGET spdlog::spdlog)
    find_package(spdlog REQUIRED)
endif()

add_library(yv_logging STATIC
    src/logging.cpp
)

target_include_directories(yv_logging PUBLIC include)
target_link_libraries(yv_logging PUBLIC spdlog::spdlog yv_console yv_static)
target_compile_features(yv_logging PUBLIC cxx_std_20)
