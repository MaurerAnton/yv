#pragma once

// yv-python-types: запросы на загрузку управляемого Python (PythonDownloadRequest, PlatformRequest, ArchRequest)
// Паритет с upstream uv-python-types/src/download_request.rs
// Пространство имён: yv::python

#include "yv/platform.hpp"
#include "yv/python_types/implementation.hpp"
#include "yv/python_types/installation_key.hpp"
#include "yv/python_types/version.hpp"
#include "yv/python_types/version_request.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>

namespace yv::python {

// ============================================================================
// Ошибки
// ============================================================================

enum class DownloadRequestErrorKind : uint8_t {
    ImplementationError,
    InvalidPythonVersion,
    EmptyRequest,
    TooManyParts,
    InvalidRequestPlatform,
    LibcDetection,
    BuildVersion,
};

struct PythonDownloadRequestError : public std::runtime_error {
    DownloadRequestErrorKind kind{DownloadRequestErrorKind::InvalidPythonVersion};

    PythonDownloadRequestError(DownloadRequestErrorKind k, const std::string& msg)
        : std::runtime_error(msg), kind(k) {}
};

// ============================================================================
// ArchRequest и PlatformRequest
// ============================================================================

/// Запрос архитектуры для управляемой установки Python.
struct ArchRequest {
    enum class Kind : uint8_t {
        Explicit,
        Environment,
    };

    Kind kind{Kind::Explicit};
    platform::Arch arch;

    ArchRequest() = default;
    ArchRequest(Kind k, platform::Arch a) : kind(k), arch(std::move(a)) {}

    static ArchRequest explicit_arch(platform::Arch a) { return ArchRequest(Kind::Explicit, std::move(a)); }
    static ArchRequest environment(platform::Arch a) { return ArchRequest(Kind::Environment, std::move(a)); }

    platform::Arch inner() const noexcept { return arch; }

    /// Удовлетворяет ли данная архитектура запросу.
    bool satisfied_by(const platform::Platform& plat) const;

    std::string to_string() const { return arch.to_string(); }

    bool operator==(const ArchRequest& other) const {
        return kind == other.kind && arch == other.arch;
    }
    bool operator!=(const ArchRequest& other) const { return !(*this == other); }
};

/// Запрос платформы (ОС + архитектура + libc).
struct PlatformRequest {
    std::optional<platform::Os> os;
    std::optional<ArchRequest> arch;
    std::optional<platform::Libc> libc;

    /// Требовать точное совпадение архитектуры, если она не задана в запросе.
    PlatformRequest with_default_arch(std::optional<platform::Arch> default_arch) const;

    /// Проверить, удовлетворяется ли запрос указанной платформой.
    bool matches(const platform::Platform& plat) const;

    std::string to_string() const;

    bool operator==(const PlatformRequest& other) const = default;
};

// ============================================================================
// PythonDownloadRequest
// ============================================================================

/// Запрос на загрузку управляемой установки Python.
struct PythonDownloadRequest {
    std::optional<VersionRequest> version;
    std::optional<ImplementationName> implementation;
    std::optional<ArchRequest> arch;
    std::optional<platform::Os> os;
    std::optional<platform::Libc> libc;
    std::optional<std::string> build;
    /// Разрешение пре-релизов. Если не задано — true при наличии version, иначе false.
    std::optional<bool> prereleases;

    PythonDownloadRequest() = default;

    PythonDownloadRequest(std::optional<VersionRequest> ver,
                          std::optional<ImplementationName> impl,
                          std::optional<ArchRequest> ar,
                          std::optional<platform::Os> o,
                          std::optional<platform::Libc> l,
                          std::optional<bool> pre);

    /// Разобрать строку запроса загрузки (например `cpython-3.12.8-linux-x86_64-gnu` или `cpython-3.12`).
    static std::variant<PythonDownloadRequest, PythonDownloadRequestError> parse(std::string_view s);

    /// Построить запрос загрузки из PythonRequest, если тип запроса совместим с загрузкой.
    static std::optional<PythonDownloadRequest> from_request(const struct PythonRequest& request);

    /// Построить запрос загрузки из конкретного ключа установки.
    static std::variant<PythonDownloadRequest, LenientImplementationName> from_installation_key(
        const PythonInstallationKey& key);

    PythonDownloadRequest with_implementation(ImplementationName impl) const;
    PythonDownloadRequest with_version(VersionRequest ver) const;
    PythonDownloadRequest with_arch(platform::Arch a) const;
    PythonDownloadRequest with_default_arch(std::optional<platform::Arch> default_arch) const;
    PythonDownloadRequest with_any_arch() const;
    PythonDownloadRequest with_os(platform::Os o) const;
    PythonDownloadRequest with_libc(platform::Libc l) const;
    PythonDownloadRequest with_prereleases(bool allowed) const;

    /// Заполнить платформу значениями из текущего окружения.
    std::variant<PythonDownloadRequest, PythonDownloadRequestError> fill_platform() const;

    /// Заполнить поле build из переменной окружения.
    std::variant<PythonDownloadRequest, PythonDownloadRequestError> fill_build_from_env() const;

    /// Заполнить значения по умолчанию (CPython, платформа, build).
    std::variant<PythonDownloadRequest, PythonDownloadRequestError> fill() const;

    /// Убрать значения по умолчанию, оставив только явно указанные пользователем сегменты.
    PythonDownloadRequest unset_defaults() const;

    /// Сбросить patch и prerelease для повторного использования запроса при обновлении.
    PythonDownloadRequest without_patch() const;

    /// Компактное строковое представление только для явно заданных сегментов.
    std::optional<std::string> simplified_display() const;

    /// Удовлетворяет ли ключ установки данному запросу.
    bool satisfied_by_key(const PythonInstallationKey& key) const;

    bool allows_prereleases() const;
    bool allows_debug() const;
    bool allows_alternative_implementations() const;

    PlatformRequest platform_request() const;

    std::string to_string() const;

    bool operator==(const PythonDownloadRequest& other) const = default;
};

} // namespace yv::python

namespace std {

template <>
struct hash<yv::python::PythonDownloadRequest> {
    std::size_t operator()(const yv::python::PythonDownloadRequest& req) const noexcept {
        return std::hash<std::string>{}(req.to_string());
    }
};

} // namespace std
