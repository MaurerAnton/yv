#include "pip_impl.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace yv {

int cmd_pip_check(const std::vector<std::string>&) {
    auto site_pkg = pip_impl::find_site_packages();
    auto pkgs = pip_impl::scan_installed(site_pkg);

    std::cout << "Checking installed packages for compatibility...\n";

    // Build name->version map
    std::map<std::string, std::string> name_to_ver;
    for (auto& p : pkgs) name_to_ver[p.name] = p.version;

    int issues = 0;
    for (const auto& p : pkgs) {
        // Check Requires-Dist dependencies
        for (const auto& [k, v] : p.metadata) {
            if (k == "Requires-Dist") {
                // Parse "name (>=version)" or "name; extra == 'test'"
                auto semicolon = v.find(';');
                std::string dep = (semicolon != std::string::npos)
                                    ? v.substr(0, semicolon) : v;
                while (!dep.empty() && dep.front() == ' ') dep.erase(0, 1);

                // Extract name
                auto paren = dep.find('(');
                std::string dep_name = (paren != std::string::npos)
                                         ? dep.substr(0, paren) : dep;
                while (!dep_name.empty() && dep_name.back() == ' ')
                    dep_name.pop_back();

                // Check if installed
                if (name_to_ver.find(dep_name) == name_to_ver.end()) {
                    std::cerr << p.name << " " << p.version
                              << " requires " << dep_name
                              << " but it is not installed.\n";
                    ++issues;
                }
            }
        }
    }

    if (issues == 0) {
        std::cout << "No broken requirements found.\n";
    } else {
        std::cout << issues << " broken requirement(s) found.\n";
    }
    return issues > 0 ? 1 : 0;
}

} // namespace yv
