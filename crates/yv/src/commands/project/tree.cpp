#include "../pip/pip_impl.hpp"
#include <iostream>
#include <string>
#include <vector>

namespace yv {

int cmd_project_tree(const std::vector<std::string>&) {
    auto sp = pip_impl::find_site_packages();
    auto pkgs = pip_impl::scan_installed(sp);

    std::cout << "Project dependency tree:\n\n";
    for (const auto& p : pkgs) {
        std::cout << p.name << " " << p.version << "\n";
        for (const auto& [k, v] : p.metadata) {
            if (k == "Requires-Dist") {
                std::cout << "  +-- " << v << "\n";
            }
        }
    }
    return 0;
}

} // namespace yv
