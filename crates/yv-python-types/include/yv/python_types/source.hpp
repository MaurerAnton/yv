#pragma once

// yv-python-types: источник обнаружения интерпретатора Python (PythonSource)
// Паритет с upstream uv-python-types/src/request.rs (enum PythonSource и его методы)
// Пространство имён: yv::python

#include <compare>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace yv::python {

/// Место обнаружения установки Python или интерпретатора.
/// Порядок объявления повторяет upstream uv-python-types.
enum class PythonSource : uint8_t {
    /// Путь был передан пользователем напрямую.
    ProvidedPath = 0,
    /// Активное виртуальное окружение (например, через VIRTUAL_ENV).
    ActiveEnvironment = 1,
    /// Активное окружение conda (через CONDA_PREFIX).
    CondaPrefix = 2,
    /// Базовое окружение conda (через CONDA_PREFIX).
    BaseCondaPrefix = 3,
    /// Обнаруженное виртуальное окружение (например, .venv).
    DiscoveredEnvironment = 4,
    /// Исполняемый файл, найденный в PATH.
    SearchPath = 5,
    /// Первый исполняемый файл, найденный в PATH.
    SearchPathFirst = 6,
    /// Исполняемый файл, найденный в реестре Windows (PEP 514).
    Registry = 7,
    /// Исполняемый файл, найденный в известных каталогах Microsoft Store.
    MicrosoftStore = 8,
    /// Установка из управляемого каталога Python в uv/yv.
    Managed = 9,
    /// Интерпретатор, запустивший `python -m uv ...`.
    ParentInterpreter = 10,
};

/// Является ли источник управляемой установкой.
inline bool source_is_managed(PythonSource source) noexcept {
    return source == PythonSource::Managed;
}

/// Можно ли использовать пре-релизную установку из этого источника без явного запроса.
inline bool source_allows_prereleases(PythonSource source) noexcept {
    return source != PythonSource::Managed &&
           source != PythonSource::Registry &&
           source != PythonSource::MicrosoftStore;
}

/// Можно ли использовать отладочную установку из этого источника без явного запроса.
inline bool source_allows_debug(PythonSource source) noexcept {
    return source != PythonSource::Managed &&
           source != PythonSource::Registry &&
           source != PythonSource::MicrosoftStore;
}

/// Можно ли использовать альтернативную реализацию Python из этого источника без явного запроса.
inline bool source_allows_alternative_implementations(PythonSource source) noexcept {
    switch (source) {
        case PythonSource::Managed:
        case PythonSource::Registry:
        case PythonSource::SearchPath:
        case PythonSource::SearchPathFirst:
        case PythonSource::MicrosoftStore:
            return false;
        case PythonSource::CondaPrefix:
        case PythonSource::BaseCondaPrefix:
        case PythonSource::ProvidedPath:
        case PythonSource::ParentInterpreter:
        case PythonSource::ActiveEnvironment:
        case PythonSource::DiscoveredEnvironment:
            return true;
    }
    return false;
}

/// Может ли источник представлять виртуальное окружение.
inline bool source_is_maybe_virtualenv(PythonSource source) noexcept {
    switch (source) {
        case PythonSource::ProvidedPath:
        case PythonSource::ActiveEnvironment:
        case PythonSource::DiscoveredEnvironment:
        case PythonSource::CondaPrefix:
        case PythonSource::BaseCondaPrefix:
        case PythonSource::ParentInterpreter:
        case PythonSource::SearchPathFirst:
            return true;
        case PythonSource::Managed:
        case PythonSource::SearchPath:
        case PythonSource::Registry:
        case PythonSource::MicrosoftStore:
            return false;
    }
    return false;
}

/// Является ли источник явным (передан пользователем или активное окружение).
inline bool source_is_explicit(PythonSource source) noexcept {
    switch (source) {
        case PythonSource::ProvidedPath:
        case PythonSource::ParentInterpreter:
        case PythonSource::ActiveEnvironment:
        case PythonSource::CondaPrefix:
            return true;
        case PythonSource::Managed:
        case PythonSource::DiscoveredEnvironment:
        case PythonSource::SearchPath:
        case PythonSource::SearchPathFirst:
        case PythonSource::Registry:
        case PythonSource::MicrosoftStore:
        case PythonSource::BaseCondaPrefix:
            return false;
    }
    return false;
}

/// Может ли источник представлять системный интерпретатор.
inline bool source_is_maybe_system(PythonSource source) noexcept {
    switch (source) {
        case PythonSource::CondaPrefix:
        case PythonSource::BaseCondaPrefix:
        case PythonSource::ParentInterpreter:
        case PythonSource::ProvidedPath:
        case PythonSource::Managed:
        case PythonSource::SearchPath:
        case PythonSource::SearchPathFirst:
        case PythonSource::Registry:
        case PythonSource::MicrosoftStore:
            return true;
        case PythonSource::ActiveEnvironment:
        case PythonSource::DiscoveredEnvironment:
            return false;
    }
    return false;
}

/// Человекочитаемое описание источника (Display в upstream).
inline constexpr std::string_view source_describe(PythonSource source) noexcept {
    switch (source) {
        case PythonSource::ProvidedPath: return "provided path";
        case PythonSource::ActiveEnvironment: return "active virtual environment";
        case PythonSource::CondaPrefix:
        case PythonSource::BaseCondaPrefix: return "conda prefix";
        case PythonSource::DiscoveredEnvironment: return "virtual environment";
        case PythonSource::SearchPath: return "search path";
        case PythonSource::SearchPathFirst: return "first executable in the search path";
        case PythonSource::Registry: return "registry";
        case PythonSource::MicrosoftStore: return "Microsoft Store";
        case PythonSource::Managed: return "managed installations";
        case PythonSource::ParentInterpreter: return "parent interpreter";
    }
    return "";
}

} // namespace yv::python

namespace std {

template <>
struct hash<yv::python::PythonSource> {
    std::size_t operator()(yv::python::PythonSource s) const noexcept {
        return std::hash<uint8_t>{}(static_cast<uint8_t>(s));
    }
};

} // namespace std
