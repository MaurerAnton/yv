#include "../pip/pip_impl.hpp"
#include "yv/client.hpp"
#include "yv/install_wheel.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>

namespace yv {

int cmd_tool_install(const std::vector<std::string>& args) {
    std::string package, from;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--from" && i+1 < args.size()) from = args[++i];
        else if (!args[i].starts_with("-")) package = args[i];
    }
    if (package.empty()) { std::cerr << "Error: package required\n"; return 1; }

    std::cout << "Installing tool: " << package << "\n";

    // Query PyPI for version
    yv::client::PypiClient pypi;
    auto versions = pypi.fetch_package_versions(package);
    if (versions.empty()) {
        std::cerr << "Error: " << package << " not found on PyPI\n";
        return 1;
    }
    std::string version = versions[0];

    // Download wheel
    auto best = pypi.find_best_wheel(package, version);
    if (!best) {
        std::cerr << "Error: no compatible wheel for " << package << "\n";
        return 1;
    }
    std::string cache = "/tmp/yv-tools";
    std::filesystem::create_directories(cache);
    auto wheel = pypi.download_dist(*best, cache);
    if (!wheel) {
        std::cerr << "Error: download failed\n";
        return 1;
    }

    // Install via real wheel installer
    yv::install::WheelInstaller inst;
    auto sp = pip_impl::find_site_packages();
    if (inst.install(*wheel, sp, true, true)) {
        std::cout << "Tool installed: " << package << " " << version << "\n";
        return 0;
    }
    std::cerr << "Error: install failed\n";
    return 1;
}

} // namespace yv
