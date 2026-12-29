#include "yv/configuration/options.hpp"

#include "yv/static.hpp"

#include <algorithm>
#include <cstdlib>

namespace yv::configuration {

// ============================================================
// Concurrency
// ============================================================

namespace {
std::optional<std::size_t> parse_positive_usize_env(std::string_view name) noexcept {
    std::string key(name);
    const char* raw = std::getenv(key.c_str());
    if (!raw || !*raw) return std::nullopt;
    try {
        std::size_t pos = 0;
        std::string val(raw);
        unsigned long long parsed = std::stoull(val, &pos);
        if (pos != val.size() || parsed == 0) return std::nullopt;
        return static_cast<std::size_t>(parsed);
    } catch (...) {
        return std::nullopt;
    }
}
} // namespace

Concurrency concurrency_from_env() {
    Concurrency c;
    if (auto v = parse_positive_usize_env(yv::statics::EnvVars::UV_CONCURRENT_DOWNLOADS)) {
        c.downloads = *v;
    }
    if (auto v = parse_positive_usize_env(yv::statics::EnvVars::UV_CONCURRENT_BUILDS)) {
        c.builds = *v;
        c.installs = *v;
    }
    if (auto v = parse_positive_usize_env(yv::statics::EnvVars::UV_CONCURRENT_INSTALLS)) {
        c.installs = *v;
    }
    if (auto v = parse_positive_usize_env(yv::statics::EnvVars::UV_CONCURRENT_CACHE_READS)) {
        c.cache_reads = *v;
    }
    return c;
}

// ============================================================
// NoBinary / NoBuild
// ============================================================

NoBinary NoBinary::from_args(std::optional<bool> no_binary,
                             std::vector<yv::PackageName> no_binary_package) {
    if (no_binary.has_value()) {
        return *no_binary ? NoBinary::all() : NoBinary::none();
    }
    if (no_binary_package.empty()) {
        return NoBinary::none();
    }
    return NoBinary::from_packages(std::move(no_binary_package));
}

NoBinary NoBinary::combine(const NoBinary& other) const {
    if (kind == NoBinaryKind::All || other.kind == NoBinaryKind::All) {
        return NoBinary::all();
    }
    if (kind == NoBinaryKind::None) return other;
    if (other.kind == NoBinaryKind::None) return *this;
    std::vector<yv::PackageName> merged = packages;
    merged.insert(merged.end(), other.packages.begin(), other.packages.end());
    return NoBinary::from_packages(std::move(merged));
}

void NoBinary::extend(const NoBinary& other) {
    *this = combine(other);
}

bool NoBinary::contains(const yv::PackageName& name) const noexcept {
    if (kind == NoBinaryKind::All) return true;
    if (kind != NoBinaryKind::Packages) return false;
    return std::find(packages.begin(), packages.end(), name) != packages.end();
}

NoBuild NoBuild::from_args(std::optional<bool> no_build,
                           std::vector<yv::PackageName> no_build_package) {
    if (no_build.has_value()) {
        return *no_build ? NoBuild::all() : NoBuild::none();
    }
    if (no_build_package.empty()) {
        return NoBuild::none();
    }
    return NoBuild::from_packages(std::move(no_build_package));
}

NoBuild NoBuild::combine(const NoBuild& other) const {
    if (kind == NoBuildKind::All || other.kind == NoBuildKind::All) {
        return NoBuild::all();
    }
    if (kind == NoBuildKind::None) return other;
    if (other.kind == NoBuildKind::None) return *this;
    std::vector<yv::PackageName> merged = packages;
    merged.insert(merged.end(), other.packages.begin(), other.packages.end());
    return NoBuild::from_packages(std::move(merged));
}

void NoBuild::extend(const NoBuild& other) {
    *this = combine(other);
}

bool NoBuild::contains(const yv::PackageName& name) const noexcept {
    if (kind == NoBuildKind::All) return true;
    if (kind != NoBuildKind::Packages) return false;
    return std::find(packages.begin(), packages.end(), name) != packages.end();
}

// ============================================================
// Reinstall / Upgrade
// ============================================================

Reinstall Reinstall::from_args(bool reinstall_flag,
                               std::vector<yv::PackageName> reinstall_pkgs) {
    if (reinstall_flag) return Reinstall::all();
    if (!reinstall_pkgs.empty()) return Reinstall::from_packages(std::move(reinstall_pkgs));
    return Reinstall::none();
}

bool Reinstall::contains(const yv::PackageName& name) const noexcept {
    if (kind == ReinstallKind::All) return true;
    if (kind != ReinstallKind::Packages) return false;
    return std::find(packages.begin(), packages.end(), name) != packages.end();
}

Upgrade Upgrade::from_args(bool upgrade_flag, std::vector<yv::PackageName> upgrade_pkgs) {
    if (upgrade_flag) return Upgrade::all();
    if (!upgrade_pkgs.empty()) return Upgrade::from_packages(std::move(upgrade_pkgs));
    return Upgrade::none();
}

bool Upgrade::contains(const yv::PackageName& name) const noexcept {
    if (kind == UpgradeKind::All) return true;
    if (kind != UpgradeKind::Packages) return false;
    return std::find(packages.begin(), packages.end(), name) != packages.end();
}

// ============================================================
// BuildOptions
// ============================================================

bool BuildOptions::no_binary_package(const yv::PackageName& package_name) const {
    switch (no_binary_mode.kind) {
        case NoBinaryKind::None:
            return false;
        case NoBinaryKind::All:
            if (no_build_mode.kind == NoBuildKind::Packages) {
                return !no_build_mode.contains(package_name);
            }
            return true;
        case NoBinaryKind::Packages:
            return no_binary_mode.contains(package_name);
    }
    return false;
}

bool BuildOptions::no_build_package(const yv::PackageName& package_name) const {
    switch (no_build_mode.kind) {
        case NoBuildKind::All:
            if (no_binary_mode.kind == NoBinaryKind::Packages) {
                return !no_binary_mode.contains(package_name);
            }
            return true;
        case NoBuildKind::None:
            return false;
        case NoBuildKind::Packages:
            return no_build_mode.contains(package_name);
    }
    return false;
}

bool BuildOptions::no_build_requirement(
    const std::optional<yv::PackageName>& package_name) const {
    if (package_name.has_value()) {
        return no_build_package(*package_name);
    }
    return no_build_mode.kind == NoBuildKind::All;
}

} // namespace yv::configuration
