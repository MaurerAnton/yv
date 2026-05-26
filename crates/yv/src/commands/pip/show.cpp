#include "pip_impl.hpp"
#include <iostream>
#include <string>
#include <vector>

namespace yv {

int cmd_pip_show(const std::vector<std::string>& args) {
    std::vector<std::string> names;
    for (const auto& a : args)
        if (!a.starts_with("-")) names.push_back(a);

    auto site_pkg = pip_impl::find_site_packages();
    auto pkgs = pip_impl::scan_installed(site_pkg);

    for (const auto& name : names) {
        bool found = false;
        for (const auto& p : pkgs) {
            if (p.name == name) {
                std::cout << "Name: " << p.name << "\n";
                std::cout << "Version: " << p.version << "\n";
                std::cout << "Location: " << p.location << "\n";
                for (const auto& [k, v] : p.metadata) {
                    if (k != "Name" && k != "Version")
                        std::cout << k << ": " << v << "\n";
                }
                std::cout << "\n";
                found = true;
                break;
            }
        }
        if (!found) std::cerr << "Package '" << name << "' not found.\n";
    }
    return 0;
}

} // namespace yv
