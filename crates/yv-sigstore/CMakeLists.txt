cmake_minimum_required(VERSION 3.20)
project(yv_sigstore VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(yv_sigstore STATIC
    src/sigstore.cpp
)
target_include_directories(yv_sigstore PUBLIC include)
target_link_libraries(yv_sigstore PUBLIC
    yv_auth
    yv_redacted
    nlohmann_json::nlohmann_json
    OpenSSL::Crypto
)
target_compile_features(yv_sigstore PUBLIC cxx_std_20)
