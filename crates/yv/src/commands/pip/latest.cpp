#include "pip_impl.hpp"
#include "yv/client.hpp"
#include <iostream>
#include <string>
#include <vector>

namespace yv {

int cmd_pip_latest(const std::vector<std::string>&) {
    auto site_pkg = pip_impl::find_site_packages();
    auto installed = pip_impl::scan_installed(site_pkg);

    std::cout << "Checking for latest versions...\n\n";

    yv::client::PypiClient pypi;
    int outdated = 0;

    for (const auto& p : installed) {
        auto versions = pypi.fetch_package_versions(p.name);
        if (versions.empty()) continue;

        std::string latest = versions[0];
        if (latest != p.version) {
            std::cout << "  " << p.name << "  " << p.version
                      << " -> " << latest << "\n";
            ++outdated;
        }
    }

    if (outdated == 0) {
        std::cout << "All packages up to date.\n";
    } else {
        std::cout << "\n" << outdated << " package(s) can be upgraded.\n";
    }
    return 0;
}

} // namespace yv
