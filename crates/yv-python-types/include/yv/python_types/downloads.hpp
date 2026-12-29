#pragma once

// yv-python-types: политика загрузки управляемого Python (PythonDownloads)
// Паритет с upstream uv-python-types/src/request.rs (enum PythonDownloads)
// Пространство имён: yv::python

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace yv::python {

/// Политика автоматического скачивания управляемых установок Python.
enum class PythonDownloads : uint8_t {
    /// Автоматически скачивать управляемые установки при необходимости.
    Automatic = 0,
    /// Не скачивать автоматически; требуется явная команда установки.
    Manual = 1,
    /// Никогда не разрешать скачивание Python.
    Never = 2,
};

/// Является ли политика автоматической.
inline bool is_automatic_downloads(PythonDownloads policy) noexcept {
    return policy == PythonDownloads::Automatic;
}

/// Строковое имя политики (kebab-case для CLI/конфигурации).
inline constexpr std::string_view downloads_to_string(PythonDownloads policy) noexcept {
    switch (policy) {
        case PythonDownloads::Automatic: return "automatic";
        case PythonDownloads::Manual: return "manual";
        case PythonDownloads::Never: return "never";
    }
    return "";
}

/// Разбор политики загрузки Python из строки (без учёта регистра).
/// Возвращает std::nullopt при недействительном значении.
inline std::optional<PythonDownloads> parse_python_downloads(std::string_view s) {
    std::string lower;
    lower.reserve(s.size());
    for (char c : s) {
        if (c >= 'A' && c <= 'Z') lower.push_back(static_cast<char>(c - 'A' + 'a'));
        else lower.push_back(c);
    }
    if (lower == "auto" || lower == "automatic" || lower == "true" || lower == "1") {
        return PythonDownloads::Automatic;
    }
    if (lower == "manual") {
        return PythonDownloads::Manual;
    }
    if (lower == "never" || lower == "false" || lower == "0") {
        return PythonDownloads::Never;
    }
    return std::nullopt;
}

/// Преобразование из bool: true -> Automatic, false -> Never.
inline PythonDownloads python_downloads_from_bool(bool value) noexcept {
    return value ? PythonDownloads::Automatic : PythonDownloads::Never;
}

} // namespace yv::python
