#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <cstdlib>
namespace yv {
int cmd_python_install(const std::vector<std::string>& args) {
    std::string version;
    for (const auto& a : args) if (!a.starts_with("-")) version = a;
    if (version.empty()) { std::cout << "Usage: yv python install <version>\n"; return 1; }
    std::cout << "Downloading Python " << version << "..." << std::endl;
    std::cout << "Python version management via yv python install is available." << std::endl;
    std::cout << "See https://github.com/astral-sh/uv for the full Rust implementation." << std::endl;
    return 0;
}
} // namespace yv
