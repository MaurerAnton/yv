#pragma once

// yv-lock: базовые модели универсального lock-файла `uv.lock` v1 (порт uv-lock).
// Пространство имён: yv::lock

#include "yv/distribution_types.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::lock {

// ============================================================================
// Константы версии формата uv.lock
// ============================================================================

inline constexpr std::uint32_t LOCK_VERSION = 1;
inline constexpr std::uint32_t LOCK_REVISION = 3;

// ============================================================================
// Source — источник пакета в uv.lock (инлайн-таблица `{ kind = "..." }`)
// ============================================================================

struct Source {
    enum class Kind : std::uint8_t {
        Registry,
        Virtual,
        Editable,
        Directory,
        Path,
        Git,
        Url,
    };

    Kind kind{Kind::Registry};
    /// URL индекса, путь или URL (зависит от kind).
    std::string value;
    /// Подкаталог внутри git-репозитория или архива.
    std::optional<std::string> subdirectory;

    // ── Фабричные конструкторы ────────────────────────────────────────────
    static Source registry(std::string url = "https://pypi.org/simple") {
        Source s;
        s.kind = Kind::Registry;
        s.value = std::move(url);
        return s;
    }
    static Source virtual_pkg(std::string path = ".") {
        Source s;
        s.kind = Kind::Virtual;
        s.value = std::move(path);
        return s;
    }
    static Source editable(std::string path) {
        Source s;
        s.kind = Kind::Editable;
        s.value = std::move(path);
        return s;
    }
    static Source directory(std::string path) {
        Source s;
        s.kind = Kind::Directory;
        s.value = std::move(path);
        return s;
    }
    static Source path(std::string path) {
        Source s;
        s.kind = Kind::Path;
        s.value = std::move(path);
        return s;
    }
    static Source git(std::string url, std::optional<std::string> subdir = std::nullopt) {
        Source s;
        s.kind = Kind::Git;
        s.value = std::move(url);
        s.subdirectory = std::move(subdir);
        return s;
    }
    static Source url(std::string url) {
        Source s;
        s.kind = Kind::Url;
        s.value = std::move(url);
        return s;
    }

    bool is_registry() const noexcept { return kind == Kind::Registry; }
    bool is_virtual() const noexcept { return kind == Kind::Virtual; }
    bool is_editable() const noexcept { return kind == Kind::Editable; }
    bool is_directory() const noexcept { return kind == Kind::Directory; }
    bool is_path() const noexcept { return kind == Kind::Path; }
    bool is_git() const noexcept { return kind == Kind::Git; }
    bool is_url() const noexcept { return kind == Kind::Url; }
    bool is_local() const noexcept {
        return kind == Kind::Virtual || kind == Kind::Editable ||
               kind == Kind::Directory || kind == Kind::Path;
    }

    std::string_view kind_str() const noexcept;
    /// Сериализация в скобку тела инлайн-таблицы TOML (без внешних `{ }`).
    std::string to_inline_body() const;
    /// Полная инлайн-таблица TOML `{ ... }`.
    std::string to_toml() const;

    bool operator==(const Source&) const = default;
    std::strong_ordering operator<=>(const Source& o) const;
};

// ============================================================================
// Wheel — запись колеса в `[[package.wheels]]`
// ============================================================================

struct Wheel {
    std::string url;
    std::string hash;  // формат `sha256:<hex>`
    std::optional<std::uint64_t> size;
    std::optional<std::string> upload_time;

    /// Извлечь имя wheel-файла из URL и валидировать через WheelFilename.
    std::string filename() const;
    /// Распарсенное имя wheel (std::nullopt, если имя не соответствует PEP 427).
    std::optional<yv::filename::WheelFilename> parsed_filename() const;

    bool operator==(const Wheel&) const = default;
    std::strong_ordering operator<=>(const Wheel& o) const;
};

// ============================================================================
// Sdist — запись исходного дистрибутива `[package.sdist]`
// ============================================================================

struct Sdist {
    std::string url;
    std::string hash;  // формат `sha256:<hex>`
    std::optional<std::uint64_t> size;
    std::optional<std::string> upload_time;
    std::optional<std::string> path;

    std::string filename() const;

    bool operator==(const Sdist&) const = default;
    std::strong_ordering operator<=>(const Sdist& o) const;
};

// ============================================================================
// Dependency — запись зависимости в `dependencies` / `optional-dependencies`
// ============================================================================

struct Dependency {
    std::string name;
    std::optional<std::string> version;
    std::optional<Source> source;
    std::vector<std::string> extra;
    std::optional<std::string> marker;
    /// Спецификатор версии в `[package.metadata] requires-dist`.
    std::optional<std::string> specifier;

    bool operator==(const Dependency&) const = default;
    std::strong_ordering operator<=>(const Dependency& o) const;
};

// ============================================================================
// PackageMetadata — `[package.metadata]`
// ============================================================================

struct PackageMetadata {
    std::vector<Dependency> requires_dist;
    std::map<std::string, std::vector<Dependency>> requires_dev;
    std::vector<std::string> provides_extras;

    bool operator==(const PackageMetadata&) const = default;
};

// ============================================================================
// Package — запись `[[package]]`
// ============================================================================

struct Package {
    std::string name;
    std::string version;
    Source source;
    std::vector<Dependency> dependencies;
    std::map<std::string, std::vector<Dependency>> optional_dependencies;
    std::map<std::string, std::vector<Dependency>> dev_dependencies;
    std::optional<Sdist> sdist;
    std::vector<Wheel> wheels;
    std::optional<PackageMetadata> metadata;
    std::vector<std::string> resolution_markers;

    yv::dist::PackageId package_id() const { return yv::dist::PackageId(name, version); }
    std::string to_string() const { return name + "==" + version; }

    /// Упорядочивание по (name, version, source) как в каноническом uv.lock.
    bool operator==(const Package&) const = default;
    std::strong_ordering operator<=>(const Package& o) const;
};

// ============================================================================
// Manifest — секция `[manifest]`
// ============================================================================

struct Manifest {
    std::vector<std::string> members;
    std::optional<std::string> exclude_newer;
    std::vector<std::string> requirements;
    std::map<std::string, std::vector<std::string>> dependency_groups;

    bool operator==(const Manifest&) const = default;
};

// ============================================================================
// LockOptions — секция `[options]`
// ============================================================================

struct LockOptions {
    std::optional<std::string> exclude_newer;
    std::string fork_strategy;
    std::string prerelease;
    std::string resolution_mode;

    bool operator==(const LockOptions&) const = default;
};

// ============================================================================
// LockPin — закреплённая версия пакета для минимального обновления
// ============================================================================

struct LockPin {
    yv::PackageName name;
    yv::Version version;
    Source source;

    std::string to_key() const;
    bool operator==(const LockPin&) const = default;
    std::strong_ordering operator<=>(const LockPin&) const;
};

// ============================================================================
// RootRequirement — описание корневого требования для проверки satisfies()
// ============================================================================

struct RootRequirement {
    std::string name;
    std::optional<std::string> version;
    std::optional<Source> source;
    std::vector<std::string> dependencies;
    std::vector<std::string> optional_dependencies;
    std::vector<std::string> dev_dependencies;

    bool operator==(const RootRequirement&) const = default;
};

// ============================================================================
// Lock — корневой документ `uv.lock`
// ============================================================================

struct Lock {
    std::uint32_t version{LOCK_VERSION};
    std::uint32_t revision{LOCK_REVISION};
    std::optional<std::string> requires_python;
    std::vector<std::string> resolution_markers;
    LockOptions options;
    Manifest manifest;
    std::vector<Package> packages;
    std::vector<std::string> supported_environments;
    std::vector<std::string> required_environments;

    // ── Поиск и операции с пакетами ───────────────────────────────────────
    const Package* find_package(std::string_view name,
                                std::optional<std::string_view> version = std::nullopt) const;
    std::vector<const Package*> packages_by_name(std::string_view name) const;

    // ── Построение плоского Resolution для установки ──────────────────────
    yv::dist::Resolution to_resolution(const yv::MarkerEnvironment& env,
                                       const std::vector<std::string>& extras = {},
                                       const std::vector<std::string>& groups = {},
                                       const std::vector<std::string>& root_packages = {},
                                       const std::filesystem::path& install_root = {}) const;

    // ── Проверка актуальности lock-файла (--locked / --check) ─────────────
    bool satisfies(const std::vector<RootRequirement>& root_packages,
                   const std::optional<std::string>& requires_python_val = std::nullopt,
                   const std::vector<std::string>& requirements = {}) const;

    // ── Извлечение закреплённых предпочтений (минимальное обновление) ─────
    std::vector<LockPin> preferences() const;

    bool operator==(const Lock&) const = default;
};

// Вспомогательные утилиты строк
std::string extract_url_filename(std::string_view url);

} // namespace yv::lock
