#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <fstream>
namespace yv {
int cmd_python_pin(const std::vector<std::string>& args) {
    std::string version;
    for (const auto& a : args) if (!a.starts_with("-")) version = a;
    if (version.empty()) { std::cout << "Usage: yv python pin <version>\n"; return 1; }
    std::ofstream out(".python-version");
    out << version << std::endl;
    std::cout << "Pinned Python version to " << version << " (saved to .python-version)" << std::endl;
    return 0;
}
} // namespace yv
