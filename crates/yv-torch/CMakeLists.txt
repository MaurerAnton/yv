cmake_minimum_required(VERSION 3.20)
project(yv_torch VERSION 0.14.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_torch STATIC
    src/torch.cpp
    src/torch_backend.cpp
    src/torch_mode.cpp
    src/strategy.cpp
)

target_include_directories(yv_torch PUBLIC include)

target_link_libraries(yv_torch PUBLIC
    yv_distribution_types
    yv_normalize
    yv_pep440
    yv_platform_tags
    yv_redacted
    yv_unix
)

target_compile_features(yv_torch PUBLIC cxx_std_20)
