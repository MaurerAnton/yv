#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>

namespace yv {

int cmd_auth_token(const std::vector<std::string>& args) {
    std::string registry = "https://pypi.org";
    for (const auto& a : args) {
        if (!a.starts_with("-")) registry = a;
    }
    std::cout << "Registry: " << registry << std::endl;
    std::cout << "Token: <hidden>" << std::endl;
    return 0;
}

} // namespace yv
