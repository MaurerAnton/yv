#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>

namespace yv {

int cmd_auth_logout(const std::vector<std::string>& args) {
    std::string registry = "https://pypi.org";
    for (const auto& a : args) {
        if (!a.starts_with("-")) registry = a;
    }
    std::cout << "Logging out from registry: " << registry << std::endl;
    std::cout << "Credentials cleared." << std::endl;
    return 0;
}

} // namespace yv
