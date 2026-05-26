#pragma once
// Internal shared helpers for pip subcommands
#include "yv/python.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <map>
#include <algorithm>
#include <iomanip>

namespace yv {
namespace pip_impl {

struct InstalledPackage {
    std::string name;
    std::string version;
    std::string location;
    std::string dist_info_dir;
    std::map<std::string, std::string> metadata;
};

inline std::string find_site_packages() {
    const char* venv = std::getenv("VIRTUAL_ENV");
    if (venv) {
        namespace fs = std::filesystem;
        for (const auto& entry : fs::directory_iterator(fs::path(venv) / "lib")) {
            if (entry.is_directory() &&
                entry.path().filename().string().starts_with("python")) {
                auto sp = entry.path() / "site-packages";
                if (fs::exists(sp)) return sp.string();
            }
        }
    }
    auto sys = yv::python::InterpreterInfo::from_system();
    if (sys && !sys->site_packages.empty()) return sys->site_packages;
    return "/usr/lib/python3/site-packages";
}

inline std::map<std::string, std::string> read_metadata(
    const std::filesystem::path& dist_info) {
    std::map<std::string, std::string> meta;
    auto meta_path = dist_info / "METADATA";
    if (!std::filesystem::exists(meta_path)) return meta;
    std::ifstream in(meta_path);
    std::string line, last_key;
    while (std::getline(in, line)) {
        while (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) break;
        if (line[0] == ' ' || line[0] == '\t') {
            if (!last_key.empty()) meta[last_key] += " " + line.substr(1);
        } else {
            auto colon = line.find(':');
            if (colon != std::string::npos) {
                last_key = line.substr(0, colon);
                std::string val = line.substr(colon + 1);
                while (!val.empty() && val.front() == ' ') val.erase(0, 1);
                meta[last_key] = val;
            }
        }
    }
    return meta;
}

inline std::vector<InstalledPackage> scan_installed(
    const std::string& site_packages) {
    std::vector<InstalledPackage> result;
    namespace fs = std::filesystem;
    if (!fs::exists(site_packages)) return result;
    for (const auto& entry : fs::directory_iterator(site_packages)) {
        auto fname = entry.path().filename().string();
        if (!entry.is_directory() || !fname.ends_with(".dist-info")) continue;
        auto dash = fname.rfind('-');
        if (dash == std::string::npos) continue;
        auto name = fname.substr(0, dash);
        auto ver_end = fname.find(".dist-info");
        auto version = fname.substr(dash + 1, ver_end - dash - 1);
        InstalledPackage pkg;
        pkg.name = name;
        pkg.version = version;
        pkg.location = site_packages;
        pkg.dist_info_dir = entry.path().string();
        pkg.metadata = read_metadata(entry.path());
        auto it = pkg.metadata.find("Name");
        if (it != pkg.metadata.end()) pkg.name = it->second;
        auto vit = pkg.metadata.find("Version");
        if (vit != pkg.metadata.end()) pkg.version = vit->second;
        result.push_back(std::move(pkg));
    }
    return result;
}

} // namespace pip_impl
} // namespace yv
