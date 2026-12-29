#pragma once

// yv-python-types: ключи установок Python (PythonInstallationKey)
// Паритет с upstream uv-python-types/src/installation_key.rs
// Пространство имён: yv::python

#include "yv/cache_key.hpp"
#include "yv/pep440.hpp"
#include "yv/platform.hpp"
#include "yv/python_types/implementation.hpp"
#include "yv/python_types/version.hpp"

#include <compare>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>

namespace yv::python {

/// Ошибка разбора PythonInstallationKey.
struct PythonInstallationKeyError : public std::runtime_error {
    std::string key;
    std::string detail;

    PythonInstallationKeyError(std::string k, std::string d)
        : std::runtime_error("Failed to parse Python installation key `" + k + "`: " + d)
        , key(std::move(k))
        , detail(std::move(d)) {}
};

/// Ключ установки Python, например `cpython-3.12.8-linux-x86_64-gnu`
/// или `cpython-3.13.1+freethreaded-macos-aarch64-none`.
struct PythonInstallationKey {
    LenientImplementationName implementation;
    uint8_t major{0};
    uint8_t minor{0};
    uint8_t patch{0};
    std::optional<yv::Prerelease> prerelease;
    platform::Platform platform;
    PythonVariant variant{PythonVariant::Default};

    PythonInstallationKey() = default;

    PythonInstallationKey(LenientImplementationName impl,
                          uint8_t maj,
                          uint8_t min,
                          uint8_t pat,
                          std::optional<yv::Prerelease> pre,
                          platform::Platform plat,
                          PythonVariant var = PythonVariant::Default)
        : implementation(std::move(impl))
        , major(maj)
        , minor(min)
        , patch(pat)
        , prerelease(pre)
        , platform(std::move(plat))
        , variant(var) {}

    /// Конструктор из PythonVersion.
    static PythonInstallationKey from_version(LenientImplementationName impl,
                                              const PythonVersion& version,
                                              platform::Platform plat,
                                              PythonVariant var = PythonVariant::Default);

    /// Разобрать ключ установки из строки.
    static std::variant<PythonInstallationKey, PythonInstallationKeyError> parse(std::string_view key);

    /// Эффективное имя реализации (для Emscripten всегда Pyodide).
    LenientImplementationName effective_implementation() const;

    /// Версия Python в виде PythonVersion.
    PythonVersion version() const {
        return PythonVersion::from_components(major, minor, patch, prerelease);
    }

    /// Формат `x.y.z` (актуально для Windows sys_version).
    std::string sys_version() const;

    uint8_t get_major() const noexcept { return major; }
    uint8_t get_minor() const noexcept { return minor; }
    uint8_t get_patch() const noexcept { return patch; }
    std::optional<yv::Prerelease> get_prerelease() const noexcept { return prerelease; }
    const platform::Platform& get_platform() const noexcept { return platform; }
    const platform::Os& os() const noexcept { return platform.os; }
    const platform::Arch& arch() const noexcept { return platform.arch; }
    const platform::Libc& libc() const noexcept { return platform.libc; }
    PythonVariant get_variant() const noexcept { return variant; }

    /// Каноническое имя исполняемого файла с minor-версией (например, `python3.12t`).
    std::string executable_name_minor() const;

    /// Каноническое имя исполняемого файла с major-версией (например, `python3`).
    std::string executable_name_major() const;

    /// Каноническое имя исполняемого файла без версии (например, `python` или `pyodidet`).
    std::string executable_name() const;

    /// Форматирование в каноническую строку ключа установки.
    std::string to_string() const;

    /// Хеширование для кэша (аналог CacheKey в upstream).
    void cache_key(yv::cache_key::CacheKeyHasher& h) const;

    bool operator==(const PythonInstallationKey& other) const;
    std::strong_ordering operator<=>(const PythonInstallationKey& other) const;
};

/// Представление ключа установки без patch и prerelease-компонентов.
struct PythonInstallationMinorVersionKey {
    PythonInstallationKey key;

    explicit PythonInstallationMinorVersionKey(PythonInstallationKey k) : key(std::move(k)) {}

    static PythonInstallationMinorVersionKey from_key(const PythonInstallationKey& k) { return PythonInstallationMinorVersionKey(k); }

    std::string to_string() const;
    void cache_key(yv::cache_key::CacheKeyHasher& h) const;

    bool operator==(const PythonInstallationMinorVersionKey& other) const;
    std::strong_ordering operator<=>(const PythonInstallationMinorVersionKey& other) const;
};

} // namespace yv::python

namespace std {

template <>
struct hash<yv::python::PythonInstallationKey> {
    std::size_t operator()(const yv::python::PythonInstallationKey& key) const noexcept {
        yv::cache_key::CacheKeyHasher h;
        key.cache_key(h);
        return static_cast<std::size_t>(h.finish());
    }
};

template <>
struct hash<yv::python::PythonInstallationMinorVersionKey> {
    std::size_t operator()(const yv::python::PythonInstallationMinorVersionKey& key) const noexcept {
        yv::cache_key::CacheKeyHasher h;
        key.cache_key(h);
        return static_cast<std::size_t>(h.finish());
    }
};

} // namespace std
