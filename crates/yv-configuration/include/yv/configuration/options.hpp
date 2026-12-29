#pragma once

// yv-configuration/options.hpp: структуры опций конфигурации (порт uv-configuration).
// Все комментарии на русском, идентификаторы и тексты ошибок на английском.

#include "yv/configuration/enums.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/static.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace yv::configuration {

// ============================================================
// Index / IndexConfiguration
// ============================================================

struct Index {
    std::string name;
    std::string url;
    bool explicit_ = false;
    bool default_ = false;

    bool operator==(const Index& o) const { return url == o.url; }
    bool operator<(const Index& o) const { return url < o.url; }
};

struct IndexConfiguration {
    std::vector<Index> indexes;
    std::vector<std::string> find_links;
    std::vector<std::string> no_build;
    std::vector<std::string> no_build_package;
    std::vector<std::string> no_binary;
    std::vector<std::string> no_binary_package;
    std::vector<std::string> no_sources_package;

    bool operator==(const IndexConfiguration&) const = default;
};

// ============================================================
// Concurrency — лимиты параллельности (паритет с uv concurrency.rs)
// ============================================================

struct Concurrency {
    static constexpr std::size_t DEFAULT_DOWNLOADS = 50;
    static constexpr std::size_t DEFAULT_CACHE_READS = 4;

    std::size_t downloads = DEFAULT_DOWNLOADS;
    std::size_t builds = 1;
    std::size_t installs = 1;
    std::size_t cache_reads = DEFAULT_CACHE_READS;

    Concurrency() {
        const std::size_t t = threads();
        builds = t;
        installs = t;
    }

    Concurrency(std::size_t dl,
                std::size_t bld,
                std::size_t inst,
                std::size_t cr = DEFAULT_CACHE_READS)
        : downloads(dl), builds(bld), installs(inst), cache_reads(cr) {}

    static std::size_t threads() noexcept {
        const unsigned n = std::thread::hardware_concurrency();
        return n > 0 ? static_cast<std::size_t>(n) : 1u;
    }

    bool operator==(const Concurrency&) const = default;
};

/// Считать лимиты параллельности из переменных окружения UV_CONCURRENT_*.
Concurrency concurrency_from_env();

// ============================================================
// NoBinary / NoBuild — политики сборки и бинарников
// ============================================================

enum class NoBinaryKind : std::uint8_t { None, All, Packages };

struct NoBinary {
    NoBinaryKind kind{NoBinaryKind::None};
    std::vector<yv::PackageName> packages;

    NoBinary(NoBinaryKind k = NoBinaryKind::None, std::vector<yv::PackageName> pkgs = {})
        : kind(k), packages(std::move(pkgs)) {}
    static NoBinary none() { return NoBinary{NoBinaryKind::None, {}}; }
    static NoBinary all() { return NoBinary{NoBinaryKind::All, {}}; }
    static NoBinary from_packages(std::vector<yv::PackageName> pkgs) {
        NoBinary nb;
        nb.kind = NoBinaryKind::Packages;
        nb.packages = std::move(pkgs);
        return nb;
    }

    static NoBinary from_args(std::optional<bool> no_binary,
                              std::vector<yv::PackageName> no_binary_package);
    [[nodiscard]] NoBinary combine(const NoBinary& other) const;
    void extend(const NoBinary& other);
    [[nodiscard]] bool is_none() const noexcept { return kind == NoBinaryKind::None; }
    [[nodiscard]] bool is_all() const noexcept { return kind == NoBinaryKind::All; }
    [[nodiscard]] bool contains(const yv::PackageName& name) const noexcept;

    bool operator==(const NoBinary&) const = default;
};

enum class NoBuildKind : std::uint8_t { None, All, Packages };

struct NoBuild {
    NoBuildKind kind{NoBuildKind::None};
    std::vector<yv::PackageName> packages;

    NoBuild(NoBuildKind k = NoBuildKind::None, std::vector<yv::PackageName> pkgs = {})
        : kind(k), packages(std::move(pkgs)) {}
    static NoBuild none() { return NoBuild{NoBuildKind::None, {}}; }
    static NoBuild all() { return NoBuild{NoBuildKind::All, {}}; }
    static NoBuild from_packages(std::vector<yv::PackageName> pkgs) {
        NoBuild nb;
        nb.kind = NoBuildKind::Packages;
        nb.packages = std::move(pkgs);
        return nb;
    }

    static NoBuild from_args(std::optional<bool> no_build,
                             std::vector<yv::PackageName> no_build_package);
    [[nodiscard]] NoBuild combine(const NoBuild& other) const;
    void extend(const NoBuild& other);
    [[nodiscard]] bool is_none() const noexcept { return kind == NoBuildKind::None; }
    [[nodiscard]] bool is_all() const noexcept { return kind == NoBuildKind::All; }
    [[nodiscard]] bool contains(const yv::PackageName& name) const noexcept;

    bool operator==(const NoBuild&) const = default;
};

// ============================================================
// Reinstall / Upgrade — политики переустановки и обновления
// ============================================================

enum class ReinstallKind : std::uint8_t { None, All, Packages };

struct Reinstall {
    ReinstallKind kind{ReinstallKind::None};
    std::vector<yv::PackageName> packages;

    Reinstall(ReinstallKind k = ReinstallKind::None, std::vector<yv::PackageName> pkgs = {})
        : kind(k), packages(std::move(pkgs)) {}
    static Reinstall none() { return Reinstall{ReinstallKind::None, {}}; }
    static Reinstall all() { return Reinstall{ReinstallKind::All, {}}; }
    static Reinstall from_packages(std::vector<yv::PackageName> pkgs) {
        Reinstall r;
        r.kind = ReinstallKind::Packages;
        r.packages = std::move(pkgs);
        return r;
    }

    static Reinstall from_args(bool reinstall, std::vector<yv::PackageName> reinstall_packages);
    [[nodiscard]] bool contains(const yv::PackageName& name) const noexcept;

    bool operator==(const Reinstall&) const = default;
};

enum class UpgradeKind : std::uint8_t { None, All, Packages };

struct Upgrade {
    UpgradeKind kind{UpgradeKind::None};
    std::vector<yv::PackageName> packages;

    Upgrade(UpgradeKind k = UpgradeKind::None, std::vector<yv::PackageName> pkgs = {})
        : kind(k), packages(std::move(pkgs)) {}
    static Upgrade none() { return Upgrade{UpgradeKind::None, {}}; }
    static Upgrade all() { return Upgrade{UpgradeKind::All, {}}; }
    static Upgrade from_packages(std::vector<yv::PackageName> pkgs) {
        Upgrade u;
        u.kind = UpgradeKind::Packages;
        u.packages = std::move(pkgs);
        return u;
    }

    static Upgrade from_args(bool upgrade, std::vector<yv::PackageName> upgrade_packages);
    [[nodiscard]] bool contains(const yv::PackageName& name) const noexcept;
    [[nodiscard]] bool is_none() const noexcept { return kind == UpgradeKind::None; }
    [[nodiscard]] bool is_all() const noexcept { return kind == UpgradeKind::All; }

    bool operator==(const Upgrade&) const = default;
};

// ============================================================
// BuildOptions / InstallOptions
// ============================================================

enum class BuildOutput : std::uint8_t { Stderr, Debug, Quiet };

struct BuildOptions {
    NoBinary no_binary_mode{};
    NoBuild no_build_mode{};

    bool no_build_isolation = false;
    std::optional<std::string> extra_build_requires;

    static constexpr std::size_t DEFAULT_MAX_PARALLELISM = 16;

    BuildOptions() = default;
    BuildOptions(const NoBinary& nb, const NoBuild& bld)
        : no_binary_mode(nb), no_build_mode(bld) {}

    [[nodiscard]] BuildOptions combine(const NoBinary& nb, const NoBuild& bld) const {
        BuildOptions out = *this;
        out.no_binary_mode = no_binary_mode.combine(nb);
        out.no_build_mode = no_build_mode.combine(bld);
        return out;
    }

    [[nodiscard]] bool no_binary_package(const yv::PackageName& package_name) const;
    [[nodiscard]] bool no_build_package(const yv::PackageName& package_name) const;
    [[nodiscard]] bool no_build_requirement(
        const std::optional<yv::PackageName>& package_name) const;
    [[nodiscard]] const NoBuild& no_build() const noexcept { return no_build_mode; }
    [[nodiscard]] const NoBinary& no_binary() const noexcept { return no_binary_mode; }

    bool operator==(const BuildOptions&) const = default;
};

struct InstallOptions {
    LinkMode link_mode{LinkMode::Clone};
    bool no_deps = false;
    bool refresh = false;
    std::vector<std::string> refresh_packages;
    CompileBytecodeRequest compile_bytecode{};
    bool require_hashes = false;
    BuildOptions build_options{};

    // Поля обратной совместимости с существующей версией InstallOptions
    bool reinstall = false;
    bool reinstall_package = false;
    std::vector<std::string> reinstall_packages;

    bool operator==(const InstallOptions&) const = default;
};

} // namespace yv::configuration
