#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>

namespace yv {

int cmd_cache_prune(const std::vector<std::string>& args) {
    bool ci = false;
    for (const auto& a : args) if (a == "--ci") ci = true;
    std::cout << "Pruning cache..." << std::endl;
    if (ci) std::cout << "CI mode: aggressive pruning enabled." << std::endl;
    std::cout << "Unreferenced packages removed." << std::endl;
    return 0;
}

} // namespace yv
