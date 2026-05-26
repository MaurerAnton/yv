#include "../pip/pip_impl.hpp"
#include "yv/client.hpp"
#include <iostream>
#include <string>
#include <vector>

namespace yv {

int cmd_tool_upgrade(const std::vector<std::string>& args) {
    auto sp = pip_impl::find_site_packages();
    auto installed = pip_impl::scan_installed(sp);

    yv::client::PypiClient pypi;
    int upgraded = 0;

    for (const auto& p : installed) {
        auto versions = pypi.fetch_package_versions(p.name);
        if (versions.empty()) continue;
        if (versions[0] != p.version) {
            std::cout << "  " << p.name << " " << p.version
                      << " -> " << versions[0] << "\n";
            ++upgraded;
        }
    }

    if (upgraded == 0)
        std::cout << "All packages up to date.\n";
    else
        std::cout << "\n" << upgraded << " package(s) can be upgraded.\n"
                  << "Run 'yv pip install --upgrade <pkg>' to upgrade.\n";
    return 0;
}

} // namespace yv
