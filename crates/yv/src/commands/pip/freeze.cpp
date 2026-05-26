#include "pip_impl.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>

namespace yv {

int cmd_pip_freeze(const std::vector<std::string>& args) {
    bool exclude_editable = false;
    for (const auto& a : args)
        if (a == "--exclude-editable") exclude_editable = true;

    auto site_pkg = pip_impl::find_site_packages();
    auto pkgs = pip_impl::scan_installed(site_pkg);

    for (const auto& p : pkgs) {
        if (exclude_editable) {
            auto direct_url = std::filesystem::path(p.dist_info_dir) /
                              "direct_url.json";
            if (std::filesystem::exists(direct_url)) continue;
        }
        std::cout << p.name << "==" << p.version << "\n";
    }
    return 0;
}

} // namespace yv
