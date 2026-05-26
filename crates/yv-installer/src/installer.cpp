#include "yv/installer.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace yv::installer {

// ============================================================
// SitePackages
// ============================================================
SitePackages::SitePackages(const std::filesystem::path& python_prefix)
    : prefix_(python_prefix) {}

SitePackages SitePackages::from_environment(const std::filesystem::path& venv) {
    SitePackages sp(venv);
    // Find site-packages
    std::filesystem::path sp_dir;
    for (auto& p : std::filesystem::recursive_directory_iterator(venv)) {
        if (p.is_directory() && p.path().filename() == "site-packages") {
            sp_dir = p.path(); break;
        }
    }
    if (sp_dir.empty()) {
        // Try common locations
        for (auto lib : {"lib/python3.13/site-packages", "lib/python3.12/site-packages",
                          "lib/python3.11/site-packages", "lib/python3.10/site-packages",
                          "Lib/site-packages"}) {
            auto test = venv / lib;
            if (std::filesystem::exists(test)) { sp_dir = test; break; }
        }
    }
    if (!sp_dir.empty()) {
        for (auto& entry : std::filesystem::directory_iterator(sp_dir)) {
            auto name = entry.path().filename().string();
            if (entry.is_directory() && name.ends_with(".dist-info")) {
                auto meta = entry.path() / "METADATA";
                auto dist_name = name.substr(0, name.size() - 10); // strip .dist-info
                std::string version = "0.0.0";
                if (std::filesystem::exists(meta)) {
                    std::ifstream in(meta);
                    std::string line;
                    while (std::getline(in, line)) {
                        if (line.starts_with("Version:")) {
                            version = line.substr(9);
                            while (!version.empty() && version.front() == ' ') version.erase(0,1);
                            break;
                        }
                    }
                }
                sp.packages_[dist_name] = {version, entry.path().string()};
            }
        }
    }
    return sp;
}

bool SitePackages::has_package(const std::string& name) const {
    return packages_.find(name) != packages_.end();
}

std::optional<std::string> SitePackages::get_version(const std::string& name) const {
    auto it = packages_.find(name);
    return it != packages_.end() ? std::optional(it->second.version) : std::nullopt;
}

void SitePackages::add_package(const std::string& name, const std::string& version,
                                const std::string& dist_info_path) {
    packages_[name] = {version, dist_info_path};
}

void SitePackages::remove_package(const std::string& name) {
    packages_.erase(name);
}

SatisfiesResult SitePackages::satisfies(const std::vector<std::string>& requirements,
                                         const std::vector<std::string>& constraints) const {
    SatisfiesResult result;
    result.satisfied = true;
    for (auto& req : requirements) {
        auto eq = req.find("==");
        std::string name = (eq != std::string::npos) ? req.substr(0, eq) : req;
        if (!has_package(name)) {
            result.satisfied = false;
            result.missing.push_back(name);
        }
    }
    return result;
}

std::vector<std::string> SitePackages::all_packages() const {
    std::vector<std::string> names;
    for (auto& [name, _] : packages_) names.push_back(name);
    return names;
}

// ============================================================
// Planner
// ============================================================
InstallPlan Planner::plan(const SitePackages& current,
                           const std::vector<std::string>& requirements,
                           InstallStrategy strategy) {
    InstallPlan plan;
    auto installed = current.all_packages();
    for (auto& req : requirements) {
        auto eq = req.find("==");
        std::string name = (eq != std::string::npos) ? req.substr(0, eq) : req;
        if (!current.has_package(name)) {
            plan.to_install.push_back(req);
        } else if (strategy == InstallStrategy::All) {
            plan.to_reinstall.push_back(req);
        }
    }
    if (strategy == InstallStrategy::OnlyRequired) {
        for (auto& name : installed) {
            bool found = false;
            for (auto& req : requirements) {
                if (req.starts_with(name)) { found = true; break; }
            }
            if (!found) plan.to_uninstall.push_back(name);
        }
    }
    return plan;
}

std::vector<std::string> Planner::compute_changes(const SitePackages& current,
                                                    const std::vector<std::string>& requirements) {
    std::vector<std::string> changes;
    auto ip = plan(current, requirements);
    for (auto& p : ip.to_install) changes.push_back("+ " + p);
    for (auto& p : ip.to_uninstall) changes.push_back("- " + p);
    for (auto& p : ip.to_reinstall) changes.push_back("* " + p);
    return changes;
}

} // namespace yv::installer
