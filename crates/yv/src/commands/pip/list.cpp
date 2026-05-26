#include "pip_impl.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <iomanip>

namespace yv {

int cmd_pip_list(const std::vector<std::string>& args) {
    std::string format = "columns";
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--format" && i + 1 < args.size()) format = args[++i];
    }

    auto site_pkg = pip_impl::find_site_packages();
    auto pkgs = pip_impl::scan_installed(site_pkg);

    if (format == "freeze") {
        for (const auto& p : pkgs)
            std::cout << p.name << "==" << p.version << "\n";
    } else if (format == "json") {
        std::cout << "[\n";
        for (size_t i = 0; i < pkgs.size(); ++i) {
            std::cout << "  {\"name\": \"" << pkgs[i].name
                      << "\", \"version\": \"" << pkgs[i].version << "\"}";
            if (i + 1 < pkgs.size()) std::cout << ",";
            std::cout << "\n";
        }
        std::cout << "]\n";
    } else {
        std::cout << "Package                  Version\n";
        std::cout << "------------------------ ----------\n";
        for (const auto& p : pkgs) {
            std::cout << std::left << std::setw(24) << p.name
                      << " " << p.version << "\n";
        }
    }
    return 0;
}

} // namespace yv
