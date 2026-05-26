#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <cstdlib>

namespace yv {

int cmd_cache_dir(const std::vector<std::string>& args) {
    (void)args;
    const char* xdg = std::getenv("XDG_CACHE_HOME");
    const char* home = std::getenv("HOME");
    std::string dir = xdg ? std::string(xdg) + "/yv" :
                      home ? std::string(home) + "/.cache/yv" : "/tmp/yv-cache";
    std::cout << dir << std::endl;
    return 0;
}

} // namespace yv
