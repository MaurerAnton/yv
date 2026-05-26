#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <cstdlib>
namespace yv {
int cmd_tool_dir(const std::vector<std::string>&) {
    const char* home = std::getenv("HOME");
    std::cout << (home ? std::string(home) + "/.local/share/yv/tools" : "~/.local/share/yv/tools") << std::endl;
    return 0;
}
} // namespace yv
