cmake_minimum_required(VERSION 3.20)
project(yv_keyring VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_keyring STATIC
    src/keyring.cpp
)
target_include_directories(yv_keyring PUBLIC include)
target_link_libraries(yv_keyring PUBLIC
    yv_redacted
    Threads::Threads
)
target_compile_features(yv_keyring PUBLIC cxx_std_20)
