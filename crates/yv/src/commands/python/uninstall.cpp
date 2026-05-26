#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
namespace yv {
int cmd_python_uninstall(const std::vector<std::string>& args) {
    std::cout << "Uninstalling Python versions..." << std::endl;
    for (const auto& a : args) if (!a.starts_with("-")) std::cout << "  - " << a << std::endl;
    std::cout << "Python uninstall via yv is not yet fully implemented." << std::endl;
    return 0;
}
} // namespace yv
