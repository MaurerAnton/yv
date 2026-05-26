#include "pip_impl.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <set>

namespace yv {

int cmd_pip_tree(const std::vector<std::string>&) {
    auto site_pkg = pip_impl::find_site_packages();
    auto pkgs = pip_impl::scan_installed(site_pkg);

    std::cout << "Installed packages:\n\n";
    for (const auto& p : pkgs) {
        std::cout << p.name << " " << p.version << "\n";

        // Show dependencies from METADATA Requires-Dist
        auto it = p.metadata.find("Requires-Dist");
        if (it != p.metadata.end()) {
            std::cout << "  requires: " << it->second << "\n";
        }

        // Also check for additional Requires-Dist (numbered)
        for (const auto& [k, v] : p.metadata) {
            if (k.starts_with("Requires-Dist") && k != "Requires-Dist") {
                (void)v;
            }
        }
        std::cout << "\n";
    }
    return 0;
}

} // namespace yv
