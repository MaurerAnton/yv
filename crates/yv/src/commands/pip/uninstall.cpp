#include "pip_impl.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>

namespace yv {

int cmd_pip_uninstall(const std::vector<std::string>& args) {
    std::vector<std::string> packages;
    bool yes = false;
    for (const auto& a : args) {
        if (a == "-y" || a == "--yes") yes = true;
        else if (!a.starts_with("-")) packages.push_back(a);
    }

    if (packages.empty()) {
        std::cerr << "Error: no packages specified.\n";
        return 1;
    }

    std::cout << "Uninstalling packages:\n";
    for (const auto& p : packages) std::cout << "  - " << p << "\n";

    if (!yes) {
        std::cout << "Continue? [y/N] ";
        std::string r; std::getline(std::cin, r);
        if (r != "y" && r != "Y" && r != "yes") {
            std::cout << "Aborted.\n";
            return 0;
        }
    }

    auto site_pkg = pip_impl::find_site_packages();
    auto pkgs = pip_impl::scan_installed(site_pkg);
    int uninstalled = 0;

    for (const auto& name : packages) {
        bool done = false;
        for (const auto& p : pkgs) {
            if (p.name == name) {
                std::error_code ec;
                // Remove .dist-info
                std::filesystem::remove_all(p.dist_info_dir, ec);

                // Remove installed files from RECORD
                auto record = std::filesystem::path(p.dist_info_dir) / "RECORD";
                if (std::filesystem::exists(record)) {
                    std::ifstream rec(record);
                    std::string line;
                    while (std::getline(rec, line)) {
                        auto comma = line.find(',');
                        if (comma != std::string::npos) {
                            auto file = line.substr(0, comma);
                            if (file.find("..") == std::string::npos) {
                                std::filesystem::remove(
                                    std::filesystem::path(site_pkg) / file, ec);
                            }
                        }
                    }
                }

                std::cout << "  Uninstalled " << name << "\n";
                ++uninstalled;
                done = true;
                break;
            }
        }
        if (!done) std::cerr << "  " << name << " not found.\n";
    }

    std::cout << "Removed " << uninstalled << " package(s).\n";
    return 0;
}

} // namespace yv
