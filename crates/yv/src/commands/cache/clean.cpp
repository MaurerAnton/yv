#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <cstdlib>

namespace yv {

int cmd_cache_clean(const std::vector<std::string>& args) {
    (void)args;
    const char* xdg = std::getenv("XDG_CACHE_HOME");
    const char* home = std::getenv("HOME");
    std::string cache_dir = xdg ? std::string(xdg) + "/yv" :
                           home ? std::string(home) + "/.cache/yv" : "/tmp/yv-cache";

    std::cout << "Cleaning cache: " << cache_dir << std::endl;
    namespace fs = std::filesystem;
    if (fs::exists(cache_dir)) {
        uintmax_t removed = 0;
        for (const auto& e : fs::directory_iterator(cache_dir)) {
            try { removed += fs::remove_all(e.path()); }
            catch (...) {}
        }
        std::cout << "Cache cleaned (" << removed << " bytes freed)" << std::endl;
    }
    return 0;
}

} // namespace yv
