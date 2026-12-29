cmake_minimum_required(VERSION 3.20)
project(yv_auth VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_auth STATIC
    src/auth.cpp
)
target_include_directories(yv_auth PUBLIC include)
target_link_libraries(yv_auth PUBLIC
    yv_static
    yv_redacted
    yv_netrc
    yv_keyring
    yv_cache_key
    nlohmann_json::nlohmann_json
    toml11::toml11
)
target_compile_features(yv_auth PUBLIC cxx_std_20)
