#pragma once

// yv-python-types: предпочтения Python и окружения (PythonPreference, EnvironmentPreference, SystemPythonRequest)
// Паритет с upstream uv-python-types/src/request.rs
// Пространство имён: yv::python

#include "yv/python_types/source.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::python {

// ============================================================================
// SystemPythonRequest
// ============================================================================

/// Флаг ограничения обнаружения системными интерпретаторами (аналог `SystemPythonRequest`).
struct SystemPythonRequest {
    bool enabled_flag{false};

    constexpr SystemPythonRequest() = default;
    explicit constexpr SystemPythonRequest(bool enabled) : enabled_flag(enabled) {}

    constexpr bool is_enabled() const noexcept { return enabled_flag; }

    bool operator==(const SystemPythonRequest&) const = default;
};

// ============================================================================
// PythonPreference
// ============================================================================

/// Предпочтение между управляемым и системным Python.
enum class PythonPreference : uint8_t {
    /// Использовать только управляемые установки; системные запрещены.
    OnlyManaged = 0,
    /// Предпочитать управляемые установки системным, но системные выше скачивания.
    Managed = 1,
    /// Предпочитать системные установки управляемым.
    System = 2,
    /// Использовать только системные установки; управляемые запрещены.
    OnlySystem = 3,
};

/// Разрешает ли предпочтение использовать данный источник.
inline bool preference_allows_source(PythonPreference pref, PythonSource source) noexcept {
    if (source != PythonSource::Managed &&
        source != PythonSource::SearchPath &&
        source != PythonSource::Registry) {
        return true;
    }
    switch (pref) {
        case PythonPreference::OnlyManaged:
            return source == PythonSource::Managed;
        case PythonPreference::Managed:
        case PythonPreference::System:
            return source == PythonSource::Managed ||
                   source == PythonSource::SearchPath ||
                   source == PythonSource::Registry;
        case PythonPreference::OnlySystem:
            return source == PythonSource::SearchPath ||
                   source == PythonSource::Registry;
    }
    return false;
}

/// Разрешает ли предпочтение управляемые установки.
inline bool preference_allows_managed(PythonPreference pref) noexcept {
    return pref != PythonPreference::OnlySystem;
}

/// Скорректировать предпочтение при установленном флаге `--system`.
inline PythonPreference preference_with_system_flag(PythonPreference pref,
                                                    SystemPythonRequest system) noexcept {
    if (pref == PythonPreference::Managed && system.is_enabled()) {
        return PythonPreference::System;
    }
    return pref;
}

/// Список источников, рассматриваемых при поиске с данным предпочтением.
inline std::vector<PythonSource> preference_sources(PythonPreference pref) {
#if defined(_WIN32)
    constexpr bool is_win = true;
#else
    constexpr bool is_win = false;
#endif
    switch (pref) {
        case PythonPreference::OnlyManaged:
            return {PythonSource::Managed};
        case PythonPreference::Managed:
            if (is_win) {
                return {PythonSource::Managed, PythonSource::SearchPath, PythonSource::Registry};
            }
            return {PythonSource::Managed, PythonSource::SearchPath};
        case PythonPreference::System:
            if (is_win) {
                return {PythonSource::SearchPath, PythonSource::Registry, PythonSource::Managed};
            }
            return {PythonSource::SearchPath, PythonSource::Managed};
        case PythonPreference::OnlySystem:
            if (is_win) {
                return {PythonSource::SearchPath, PythonSource::Registry};
            }
            return {PythonSource::SearchPath};
    }
    return {};
}

/// Отображаемое описание предпочтения (Display в upstream).
inline constexpr std::string_view preference_to_string(PythonPreference pref) noexcept {
    switch (pref) {
        case PythonPreference::OnlyManaged: return "only managed";
        case PythonPreference::Managed: return "prefer managed";
        case PythonPreference::System: return "prefer system";
        case PythonPreference::OnlySystem: return "only system";
    }
    return "";
}

/// Разбор строки предпочтения (kebab-case и распространённые алиасы).
inline std::optional<PythonPreference> parse_python_preference(std::string_view s) {
    if (s == "only-managed") return PythonPreference::OnlyManaged;
    if (s == "managed") return PythonPreference::Managed;
    if (s == "system") return PythonPreference::System;
    if (s == "only-system") return PythonPreference::OnlySystem;
    return std::nullopt;
}

// ============================================================================
// EnvironmentPreference
// ============================================================================

/// Предпочтение при выборе окружения (виртуальное vs системное).
enum class EnvironmentPreference : uint8_t {
    /// Только виртуальные окружения, системное запрещено.
    OnlyVirtual = 0,
    /// Предпочитать виртуальные окружения, разрешать системное при явном выборе.
    ExplicitSystem = 1,
    /// Разрешить любое окружение.
    Any = 2,
    /// Только системное окружение, игнорировать виртуальные.
    OnlySystem = 3,
};

/// Определить EnvironmentPreference по флагу `--system` и свойству изменяемости операции.
inline EnvironmentPreference environment_preference_from_system_flag(SystemPythonRequest system,
                                                                     bool mutable_op) noexcept {
    if (system.is_enabled()) return EnvironmentPreference::OnlySystem;
    return mutable_op ? EnvironmentPreference::ExplicitSystem : EnvironmentPreference::Any;
}

} // namespace yv::python
