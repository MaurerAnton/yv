#pragma once

// yv-configuration/target_triple.hpp: порт uv-configuration::target_triple.
// Поддержка всех 81 целевых триплетов upstream с преобразованием в yv::tags::Platform
// и yv::MarkerEnvironment для универсального разрешения.

#include "yv/normalize.hpp"
#include "yv/pep508.hpp"
#include "yv/platform_tags.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::configuration {

/// Все поддерживаемые целевые триплеты (паритет с uv_configuration::TargetTriple).
enum class TargetTripleKind : std::uint8_t {
    Windows,
    Linux,
    Macos,
    X8664PcWindowsMsvc,
    Aarch64PcWindowsMsvc,
    I686PcWindowsMsvc,
    X8664UnknownLinuxGnu,
    Aarch64AppleDarwin,
    X8664AppleDarwin,
    Aarch64UnknownLinuxGnu,
    Aarch64UnknownLinuxMusl,
    X8664UnknownLinuxMusl,
    S390XUnknownLinuxGnu,
    Powerpc64LeUnknownLinuxGnu,
    LoongArch64UnknownLinuxGnu,
    Riscv64UnknownLinuxGnu,
    X8664Manylinux2014,
    X8664Manylinux217,
    X8664Manylinux228,
    X8664Manylinux231,
    X8664Manylinux232,
    X8664Manylinux233,
    X8664Manylinux234,
    X8664Manylinux235,
    X8664Manylinux236,
    X8664Manylinux237,
    X8664Manylinux238,
    X8664Manylinux239,
    X8664Manylinux240,
    Aarch64Manylinux2014,
    Aarch64Manylinux217,
    Aarch64Manylinux228,
    Aarch64Manylinux231,
    Aarch64Manylinux232,
    Aarch64Manylinux233,
    Aarch64Manylinux234,
    Aarch64Manylinux235,
    Aarch64Manylinux236,
    Aarch64Manylinux237,
    Aarch64Manylinux238,
    Aarch64Manylinux239,
    Aarch64Manylinux240,
    S390XManylinux2014,
    S390XManylinux217,
    S390XManylinux228,
    S390XManylinux231,
    S390XManylinux232,
    S390XManylinux233,
    S390XManylinux234,
    S390XManylinux235,
    S390XManylinux236,
    S390XManylinux237,
    S390XManylinux238,
    S390XManylinux239,
    S390XManylinux240,
    Powerpc64LeManylinux2014,
    Powerpc64LeManylinux217,
    Powerpc64LeManylinux228,
    Powerpc64LeManylinux231,
    Powerpc64LeManylinux232,
    Powerpc64LeManylinux233,
    Powerpc64LeManylinux234,
    Powerpc64LeManylinux235,
    Powerpc64LeManylinux236,
    Powerpc64LeManylinux237,
    Powerpc64LeManylinux238,
    Powerpc64LeManylinux239,
    Powerpc64LeManylinux240,
    LoongArch64Manylinux236,
    LoongArch64Manylinux237,
    LoongArch64Manylinux238,
    LoongArch64Manylinux239,
    LoongArch64Manylinux240,
    Aarch64LinuxAndroid,
    X8664LinuxAndroid,
    Wasm32Pyodide2024,
    Wasm32Pyodide2025,
    Wasm32PyEmscripten2026_0,
    Arm64Ios,
    Arm64IosSimulator,
    X8664IosSimulator,
};

/// Целевой триплет кросс-платформенного разрешения.
///
/// Сохраняет обратную совместимость с предыдущим `TargetTriple { optional<string> triple; }`:
/// при заданном `kind` (или заполненном `triple`) можно вызывать `platform()`, `markers()`
/// и `manylinux_compatible()`.
struct TargetTriple {
    std::optional<TargetTripleKind> kind;
    /// Сырая строка триплета (для обратной совместимости и диагностики).
    std::optional<std::string> triple;

    TargetTriple() = default;
    explicit TargetTriple(TargetTripleKind k) : kind(k) {}
    explicit TargetTriple(std::string raw);

    static TargetTriple parse(std::string_view s);
    static std::optional<TargetTriple> try_parse(std::string_view s) noexcept;
    static TargetTriple windows() { return TargetTriple(TargetTripleKind::Windows); }
    static TargetTriple linux() { return TargetTriple(TargetTripleKind::Linux); }
    static TargetTriple macos() { return TargetTriple(TargetTripleKind::Macos); }

    /// Каноническая строка триплета (для сериализации и сопоставления).
    [[nodiscard]] std::string to_string() const;
    [[nodiscard]] bool has_value() const noexcept { return kind.has_value() || triple.has_value(); }
    [[nodiscard]] bool is_empty() const noexcept { return !has_value(); }

    /// Получить платформу `yv::tags::Platform` (ОС + архитектура + версия libc/деплоймента).
    [[nodiscard]] yv::tags::Platform platform() const;

    /// Совместим ли триплет с manylinux (any linux/manylinux/musllinux).
    [[nodiscard]] bool manylinux_compatible() const noexcept;

    /// Переопределить платформенные маркеры в базовом MarkerEnvironment,
    /// сохранив версию Python.
    [[nodiscard]] yv::MarkerEnvironment markers(const yv::MarkerEnvironment& base) const;

    bool operator==(const TargetTriple&) const = default;
};

// ============================================================
// Constraints / Overrides / Excludes / DependencyModifiers / NoSources
// ============================================================

/// Множество ограничений версий для требований (паритет с constraints.rs).
struct Constraints {
    // Обратная совместимость: пути к файлам ограничений/переопределений/исключений.
    std::vector<std::string> constraint_files;
    std::vector<std::string> build_constraint_files;
    std::vector<std::string> override_files;
    std::vector<std::string> exclude_files;

    /// Ограничения, сгруппированные по имени пакета (с сохранением порядка).
    std::map<yv::PackageName, std::vector<yv::Requirement>> entries;

    Constraints() = default;
    static Constraints from_requirements(const std::vector<yv::Requirement>& requirements);

    [[nodiscard]] std::optional<std::vector<yv::Requirement>> get(
        const yv::PackageName& name) const;

    [[nodiscard]] std::vector<yv::Requirement> requirements() const;

    /// Применить ограничения к списку требований (аналогично `Constraints::apply`).
    [[nodiscard]] std::vector<yv::Requirement> apply(
        const std::vector<yv::Requirement>& requirements) const;

    bool operator==(const Constraints&) const = default;
};

/// Целевой пакет для переопределения или исключения зависимости.
struct PackageTarget {
    yv::PackageName name;
    std::optional<yv::Version> version;

    [[nodiscard]] const yv::Version* version_ptr() const noexcept {
        return version.has_value() ? &*version : nullptr;
    }

    bool operator==(const PackageTarget&) const = default;
    bool operator<(const PackageTarget& o) const {
        if (name != o.name) return name < o.name;
        if (!version.has_value() && !o.version.has_value()) return false;
        if (!version.has_value()) return true;
        if (!o.version.has_value()) return false;
        return *version < *o.version;
    }
};

struct PackageOverride {
    PackageTarget package;
    std::vector<yv::Requirement> dependencies;

    bool operator==(const PackageOverride&) const = default;
};

struct PackageExclusionTarget {
    yv::PackageName name;
    std::optional<yv::Version> version;

    [[nodiscard]] const yv::Version* version_ptr() const noexcept {
        return version.has_value() ? &*version : nullptr;
    }

    bool operator==(const PackageExclusionTarget&) const = default;
};

struct PackageExclusion {
    PackageExclusionTarget package;
    std::vector<yv::PackageName> dependencies;

    bool operator==(const PackageExclusion&) const = default;
};

/// Глобальные и привязанные к версии пакета переопределения (overrides.rs).
struct Overrides {
    std::vector<yv::Requirement> global_requirements_list;
    std::vector<PackageOverride> scoped_overrides;

    Overrides() = default;
    static Overrides from_requirements(std::vector<yv::Requirement> requirements);
    static Overrides from_entries(std::vector<PackageOverride> entries);

    [[nodiscard]] const std::vector<yv::Requirement>& global_requirements() const noexcept {
        return global_requirements_list;
    }
    [[nodiscard]] bool has_scoped_package(const yv::PackageName& package) const noexcept;
    [[nodiscard]] bool has_exact_scope(const yv::PackageName& package,
                                       const yv::Version& version) const noexcept;

    /// Применить переопределения для конкретного пакета/версии.
    [[nodiscard]] std::vector<yv::Requirement> apply_for_package(
        const std::optional<PackageTarget>& package,
        const std::vector<yv::Requirement>& requirements) const;

    bool operator==(const Overrides&) const = default;
};

/// Глобальные и привязанные к пакету версии исключения зависимостей (excludes.rs).
struct Excludes {
    std::vector<yv::PackageName> global;
    std::vector<PackageExclusion> scoped;

    Excludes() = default;
    static Excludes from_entries(const std::vector<PackageExclusion>& entries);

    [[nodiscard]] bool contains(const yv::PackageName& dependency) const noexcept;
    [[nodiscard]] bool contains_for(const yv::PackageName& package,
                                    const yv::Version& version,
                                    const yv::PackageName& dependency) const noexcept;
    [[nodiscard]] bool has_scoped_package(const yv::PackageName& package) const noexcept;

    bool operator==(const Excludes&) const = default;
};

struct BuildConstraints {
    Constraints constraints;
    std::vector<std::string> files;
    bool operator==(const BuildConstraints&) const = default;
};

/// Объединённые модификаторы зависимостей (dependency_modifier.rs).
struct DependencyModifiers {
    Overrides overrides;
    Excludes excludes;

    DependencyModifiers() = default;
    DependencyModifiers(Overrides ov, Excludes ex)
        : overrides(std::move(ov)), excludes(std::move(ex)) {}

    [[nodiscard]] bool is_excluded(const yv::PackageName& dependency) const noexcept {
        return excludes.contains(dependency);
    }
    [[nodiscard]] bool is_excluded_for(const yv::PackageName& package,
                                       const yv::Version& version,
                                       const yv::PackageName& dependency) const noexcept {
        return excludes.contains_for(package, version, dependency);
    }
    [[nodiscard]] bool has_scoped_package(const yv::PackageName& package) const noexcept {
        return overrides.has_scoped_package(package) || excludes.has_scoped_package(package);
    }
};

/// Политика отключения источников (sources.rs).
struct NoSources {
    enum class Kind : std::uint8_t { None, All, Packages };

    Kind kind{Kind::None};
    std::vector<yv::PackageName> packages;

    static NoSources none() { return NoSources{Kind::None, {}}; }
    static NoSources all() { return NoSources{Kind::All, {}}; }
    static NoSources from_packages(std::vector<yv::PackageName> pkgs) {
        return NoSources{Kind::Packages, std::move(pkgs)};
    }

    static NoSources from_args(std::optional<bool> no_sources,
                               std::vector<yv::PackageName> no_sources_package);
    [[nodiscard]] bool all_disabled() const noexcept { return kind == Kind::All; }
    [[nodiscard]] bool for_package(const yv::PackageName& package) const noexcept;
    [[nodiscard]] bool is_none() const noexcept { return kind == Kind::None; }
    [[nodiscard]] NoSources combine(const NoSources& other) const;

    bool operator==(const NoSources&) const = default;
};

} // namespace yv::configuration
