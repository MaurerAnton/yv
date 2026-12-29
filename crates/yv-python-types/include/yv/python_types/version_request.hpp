#pragma once

// yv-python-types: запросы на Python (VersionRequest, PythonRequest, ExecutableName)
// Паритет с upstream uv-python-types/src/request.rs и version_request.rs
// Пространство имён: yv::python

#include "yv/pep440.hpp"
#include "yv/platform.hpp"
#include "yv/python_types/implementation.hpp"
#include "yv/python_types/source.hpp"
#include "yv/python_types/version.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::python {

// ============================================================================
// PythonRequestError
// ============================================================================

struct PythonRequestError : public std::runtime_error {
    enum class Kind : uint8_t {
        InvalidVersionRequest,
        LatestVersionRequest,
    };

    Kind kind{Kind::InvalidVersionRequest};

    explicit PythonRequestError(Kind k, const std::string& detail = "")
        : std::runtime_error(
              k == Kind::LatestVersionRequest
                  ? "Requesting the 'latest' Python version is not yet supported"
                  : "Invalid version request: " + detail)
        , kind(k) {}
};

// ============================================================================
// ExecutableName
// ============================================================================

/// Кандидат имени исполняемого файла Python (для поиска в PATH).
struct ExecutableName {
    std::optional<ImplementationName> implementation;
    std::optional<uint8_t> major;
    std::optional<uint8_t> minor;
    std::optional<uint8_t> patch;
    std::optional<yv::Prerelease> prerelease;
    PythonVariant variant{PythonVariant::Default};

    ExecutableName() = default;

    ExecutableName with_implementation(ImplementationName impl) const {
        ExecutableName copy = *this;
        copy.implementation = impl;
        return copy;
    }
    ExecutableName with_major(uint8_t maj) const {
        ExecutableName copy = *this;
        copy.major = maj;
        return copy;
    }
    ExecutableName with_minor(uint8_t min) const {
        ExecutableName copy = *this;
        copy.minor = min;
        return copy;
    }
    ExecutableName with_patch(uint8_t pat) const {
        ExecutableName copy = *this;
        copy.patch = pat;
        return copy;
    }
    ExecutableName with_prerelease(yv::Prerelease pre) const {
        ExecutableName copy = *this;
        copy.prerelease = pre;
        return copy;
    }
    ExecutableName with_variant(PythonVariant var) const {
        ExecutableName copy = *this;
        copy.variant = var;
        return copy;
    }

    /// Отображаемое имя файла (например, `python3.12t`, `pypy3.10`).
    std::string to_string() const;

    bool operator==(const ExecutableName& other) const = default;
};

// ============================================================================
// VersionRequest
// ============================================================================

/// Запрос на версию Python при обнаружении интерпретатора.
struct VersionRequest {
    enum class Kind : uint8_t {
        Default = 0,
        Any = 1,
        Major = 2,
        MajorMinor = 3,
        MajorMinorPatch = 4,
        MajorMinorPrerelease = 5,
        MajorMinorPatchPrerelease = 6,
        Range = 7,
    };

    Kind kind{Kind::Default};
    uint8_t major{0};
    uint8_t minor{0};
    uint8_t patch{0};
    std::optional<yv::Prerelease> prerelease;
    PythonVariant variant{PythonVariant::Default};
    yv::VersionSpecifiers specifiers;

    VersionRequest() = default;

    static VersionRequest make_default() { return VersionRequest{}; }
    static VersionRequest make_any() {
        VersionRequest r;
        r.kind = Kind::Any;
        return r;
    }
    static VersionRequest make_major(uint8_t maj, PythonVariant var = PythonVariant::Default) {
        VersionRequest r;
        r.kind = Kind::Major;
        r.major = maj;
        r.variant = var;
        return r;
    }
    static VersionRequest make_major_minor(uint8_t maj, uint8_t min,
                                           PythonVariant var = PythonVariant::Default) {
        VersionRequest r;
        r.kind = Kind::MajorMinor;
        r.major = maj;
        r.minor = min;
        r.variant = var;
        return r;
    }
    static VersionRequest make_major_minor_patch(uint8_t maj, uint8_t min, uint8_t pat,
                                                 PythonVariant var = PythonVariant::Default) {
        VersionRequest r;
        r.kind = Kind::MajorMinorPatch;
        r.major = maj;
        r.minor = min;
        r.patch = pat;
        r.variant = var;
        return r;
    }
    static VersionRequest make_major_minor_prerelease(uint8_t maj, uint8_t min,
                                                      yv::Prerelease pre,
                                                      PythonVariant var = PythonVariant::Default) {
        VersionRequest r;
        r.kind = Kind::MajorMinorPrerelease;
        r.major = maj;
        r.minor = min;
        r.prerelease = pre;
        r.variant = var;
        return r;
    }
    static VersionRequest make_major_minor_patch_prerelease(uint8_t maj, uint8_t min, uint8_t pat,
                                                            yv::Prerelease pre,
                                                            PythonVariant var = PythonVariant::Default) {
        VersionRequest r;
        r.kind = Kind::MajorMinorPatchPrerelease;
        r.major = maj;
        r.minor = min;
        r.patch = pat;
        r.prerelease = pre;
        r.variant = var;
        return r;
    }
    static VersionRequest make_range(yv::VersionSpecifiers specs,
                                     PythonVariant var = PythonVariant::Default) {
        VersionRequest r;
        r.kind = Kind::Range;
        r.specifiers = std::move(specs);
        r.variant = var;
        return r;
    }

    /// Создать запрос из известных компонентов.
    static VersionRequest from_components(uint8_t maj, uint8_t min, uint8_t pat,
                                          std::optional<yv::Prerelease> pre,
                                          PythonVariant var = PythonVariant::Default);

    /// Создать запрос из VersionSpecifiers (одиночный `==` сворачивается в конкретную версию).
    static VersionRequest from_specifiers(const yv::VersionSpecifiers& specs,
                                          PythonVariant var = PythonVariant::Default);

    /// Разобрать строку запроса версии (`3.12`, `3.13t`, `3.13.0rc1`, `>=3.10,<3.13`).
    static std::variant<VersionRequest, PythonRequestError> parse(std::string_view s);

    /// Построить запрос версии из PythonVersion.
    static std::variant<VersionRequest, PythonRequestError> from_python_version(
        const PythonVersion& version);

    /// Удалить patch и prerelease из запроса.
    VersionRequest only_minor() const;

    /// Вернуть запрос без patch-компонента.
    VersionRequest without_patch() const;

    /// Возможные имена исполняемых файлов для данного запроса.
    std::vector<ExecutableName> executable_names(
        std::optional<ImplementationName> impl = std::nullopt) const;

    std::optional<uint8_t> get_major() const noexcept;
    std::optional<uint8_t> get_minor() const noexcept;
    std::optional<uint8_t> get_patch() const noexcept;
    std::optional<yv::Prerelease> get_prerelease() const noexcept;
    std::optional<PythonVariant> get_variant() const noexcept;

    bool has_patch() const noexcept;
    bool allows_prereleases() const;
    bool is_debug() const noexcept;
    bool is_freethreaded() const noexcept;

    /// Проверка поддержки версии данным инструментом (Python >= 3.6, free-threading >= 3.13).
    /// Возвращает std::nullopt при успехе, иначе текст ошибки.
    std::optional<std::string> check_supported() const;

    /// Преобразовать запрос для конкретного источника (Default -> Any для явных источников).
    VersionRequest into_request_for_source(PythonSource source) const;

    /// Проверка совместимости запроса версии с PythonVersion.
    bool matches_version(const PythonVersion& version) const;

    /// Алиас имени для совместимости с интерпретатором.
    bool matches_interpreter_version(const PythonVersion& version) const {
        return matches_version(version);
    }

    /// Проверка совместимости major/minor с запросом.
    bool matches_major_minor(uint8_t maj, uint8_t min) const;

    /// Проверка совместимости major/minor/patch/prerelease с запросом.
    bool matches_major_minor_patch_prerelease(uint8_t maj, uint8_t min, uint8_t pat,
                                              std::optional<yv::Prerelease> pre) const;

    /// Конвертация в конкретную версию PEP 440, если запрос конкретный.
    std::optional<yv::Version> as_pep440_version() const;

    /// Конвертация в VersionSpecifiers диапазона совместимых версий.
    std::optional<yv::VersionSpecifiers> as_pep440_specifiers() const;

    /// Отображаемая каноническая строка запроса.
    std::string to_string() const;

    bool operator==(const VersionRequest& other) const = default;
};

} // namespace yv::python

namespace std {

template <>
struct hash<yv::python::VersionRequest> {
    std::size_t operator()(const yv::python::VersionRequest& req) const noexcept {
        return std::hash<std::string>{}(req.to_string());
    }
};

template <>
struct hash<yv::python::ExecutableName> {
    std::size_t operator()(const yv::python::ExecutableName& name) const noexcept {
        return std::hash<std::string>{}(name.to_string());
    }
};

} // namespace std
