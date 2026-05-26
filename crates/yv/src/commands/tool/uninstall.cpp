#include "../pip/pip_impl.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>

namespace yv {

int cmd_tool_uninstall(const std::vector<std::string>& args) {
    std::vector<std::string> packages;
    for (const auto& a : args) if (!a.starts_with("-")) packages.push_back(a);
    if (packages.empty()) { std::cerr << "Error: no packages\n"; return 1; }

    auto sp = pip_impl::find_site_packages();
    auto pkgs = pip_impl::scan_installed(sp);

    for (const auto& name : packages) {
        for (const auto& p : pkgs) {
            if (p.name == name) {
                std::error_code ec;
                std::filesystem::remove_all(p.dist_info_dir, ec);
                std::cout << "Uninstalled " << name << "\n";
            }
        }
    }
    return 0;
}

} // namespace yv
