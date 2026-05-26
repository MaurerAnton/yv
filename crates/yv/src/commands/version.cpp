#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <sstream>

namespace yv {

int cmd_version(const std::vector<std::string>& args) {
    (void)args;

    // yv version information
    std::cout << "yv " << VERSION << std::endl;
    std::cout << "Build target: " <<
#ifdef __linux__
        "x86_64-unknown-linux-gnu"
#elif defined(__APPLE__)
        "aarch64-apple-darwin"
#elif defined(_WIN32)
        "x86_64-pc-windows-msvc"
#else
        "unknown"
#endif
        << std::endl;
    std::cout << "C++ Standard: C++20" << std::endl;
    std::cout << "Compiler: " <<
#ifdef __clang__
        "Clang " << __clang_major__ << "." << __clang_minor__
#elif defined(__GNUC__)
        "GCC " << __GNUC__ << "." << __GNUC_MINOR__
#else
        "Unknown"
#endif
        << std::endl;
    std::cout << "Dependencies: CLI11, spdlog, nlohmann/json, toml11, cpp-httplib" << std::endl;
    std::cout << std::endl;
    std::cout << "YV is a C++ port of uv (https://github.com/astral-sh/uv)" << std::endl;
    std::cout << "uv is an extremely fast Python package manager written in Rust." << std::endl;
    std::cout << "YV aims to provide equivalent functionality in idiomatic C++20." << std::endl;

    return 0;
}

} // namespace yv
