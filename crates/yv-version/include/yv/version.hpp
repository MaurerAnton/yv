#pragma once

#include <string>
#include <string_view>

namespace yv {

/// Возвращает строку версии приложения (синхронизирована с uv 0.14.0).
constexpr const char* version() {
    return "0.14.0";
}

/// Возвращает короткий хэш коммита (если задан при сборке).
constexpr const char* short_commit_hash() {
#ifdef YV_GIT_SHA
    return YV_GIT_SHA;
#else
    return "";
#endif
}

/// Возвращает дату коммита (если задана при сборке).
constexpr const char* commit_date() {
#ifdef YV_COMMIT_DATE
    return YV_COMMIT_DATE;
#else
    return "";
#endif
}

/// Структура с полной информацией о версии (аналог uv-version VersionInfo).
struct VersionInfo {
    std::string version;
    std::string short_commit_hash;
    std::string commit_date;

    /// Собрать текущую информацию о версии.
    static VersionInfo current() {
        return VersionInfo{
            std::string(yv::version()),
            std::string(yv::short_commit_hash()),
            std::string(yv::commit_date()),
        };
    }

    /// Строковое представление версии в формате CLI.
    std::string to_string() const {
        std::string result = version;
        if (!short_commit_hash.empty()) {
            result += " (";
            result += short_commit_hash;
            if (!commit_date.empty()) {
                result += " ";
                result += commit_date;
            }
            result += ")";
        } else if (!commit_date.empty()) {
            result += " (";
            result += commit_date;
            result += ")";
        }
        return result;
    }

    /// Неявное преобразование в std::string.
    operator std::string() const {
        return to_string();
    }
};

} // namespace yv
