#pragma once
#include <string>
#include <vector>
#include <optional>
#include <filesystem>
#include "yv/distribution_types.hpp"
#include "yv/pep440.hpp"

namespace yv::installer {

/// Installation strategy
enum class InstallStrategy { OnlyRequired, All };

/// Result of checking if requirements are satisfied
struct SatisfiesResult {
    bool satisfied{false};
    std::vector<std::string> missing;
    std::vector<std::string> conflicts;
    std::vector<std::string> to_reinstall;
};

/// Site-packages manager — tracks what's installed
class SitePackages {
public:
    SitePackages() = default;
    explicit SitePackages(const std::filesystem::path& python_prefix);

    /// Load installed packages from the environment
    static SitePackages from_environment(const std::filesystem::path& venv);

    /// Check if a package is installed
    bool has_package(const std::string& name) const;

    /// Get installed version of a package
    std::optional<std::string> get_version(const std::string& name) const;

    /// Add a package to the installed set
    void add_package(const std::string& name, const std::string& version,
                     const std::string& dist_info_path);

    /// Remove a package from tracking
    void remove_package(const std::string& name);

    /// Check if requirements are satisfied
    SatisfiesResult satisfies(const std::vector<std::string>& requirements,
                               const std::vector<std::string>& constraints) const;

    /// Get all installed package names
    std::vector<std::string> all_packages() const;

    /// Number of installed packages
    size_t size() const { return packages_.size(); }

private:
    struct PkgInfo { std::string version; std::string dist_info; };
    std::unordered_map<std::string, PkgInfo> packages_;
    std::filesystem::path prefix_;
};

/// Install plan — what to install/uninstall
struct InstallPlan {
    std::vector<std::string> to_install;
    std::vector<std::string> to_uninstall;
    std::vector<std::string> to_reinstall;
    bool empty() const { return to_install.empty() && to_uninstall.empty() && to_reinstall.empty(); }
};

/// Planner — computes install/uninstall plan
class Planner {
public:
    /// Compute plan from current state and desired requirements
    static InstallPlan plan(const SitePackages& current,
                            const std::vector<std::string>& requirements,
                            InstallStrategy strategy = InstallStrategy::OnlyRequired);

    /// Compute what needs to change
    static std::vector<std::string> compute_changes(const SitePackages& current,
                                                     const std::vector<std::string>& requirements);
};

} // namespace yv::installer
