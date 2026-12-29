#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace yv::globfilter {

// ============================================================
// Ошибки разбора PortableGlob (паритет с PortableGlobError)
// ============================================================

/// Ошибки разбора glob-паттерна по правилам PEP 639 / uv.
struct PortableGlobError : public std::runtime_error {
    enum class Kind {
        GlobError,
        ParentDirectory,
        InvalidCharacter,
        InvalidCharacterUv,
        InvalidBackslash,
        InvalidEscapee,
        InvalidCharacterRange,
        TooManyStars,
        TrailingEscape,
    };

    Kind kind{Kind::GlobError};
    std::string glob;
    std::size_t pos{0};
    char invalid{'\0'};
    std::string detail;

    PortableGlobError(Kind k, std::string g, std::size_t p, char inv, std::string msg, std::string det = {})
        : std::runtime_error(msg)
        , kind(k)
        , glob(std::move(g))
        , pos(p)
        , invalid(inv)
        , detail(std::move(det)) {}

    /// Возвращает подсказку пользователю, если применимо (аналог Hinted).
    std::optional<std::string> hint() const {
        if (kind == Kind::InvalidCharacterUv) {
            return "Characters can be escaped with a backslash";
        }
        return std::nullopt;
    }
};

/// Псевдоним для совместимости.
using GlobError = PortableGlobError;

/// Режим парсера глоба (аналог PortableGlobParser).
enum class PortableGlobParser {
    /// Строгий PEP 639 (обратный слэш запрещён).
    Pep639,
    /// Расширенный режим uv (обратный слэш экранирует следующий символ, кроме '/' и '\\').
    Uv,
};

// ============================================================
// PortableGlob: скомпилированный glob-паттерн
// ============================================================

/// Скомпилированный портируемый glob-паттерн (поддерживает *, ?, **, [...], {a,b}, экранирование).
class PortableGlob {
public:
    struct Impl;

    PortableGlob() = default;

    /// Разобрать и проверить glob по правилам PEP 639 / uv.
    static PortableGlob parse(std::string_view pattern, PortableGlobParser mode = PortableGlobParser::Pep639);

    /// Исходный паттерн.
    const std::string& pattern() const { return pattern_; }

    /// Проверить, соответствует ли путь `path` всему паттерну.
    bool is_match(std::string_view path) const;
    bool is_match(const std::string& path) const { return is_match(std::string_view(path)); }

    /// Проверить, соответствует ли путь `path` (используя std::filesystem::path).
    bool is_match(const std::filesystem::path& path) const {
        return is_match(std::string_view(path.generic_string()));
    }

    /// Проверить, может ли паттерн соответствовать потомку каталога `dir_path`.
    bool can_match_descendant(std::string_view dir_path) const;

private:
    std::string pattern_;
    std::shared_ptr<const Impl> impl_;
};

// ============================================================
// GlobDirFilter: фильтр обхода дерева каталогов
// ============================================================

/// Фильтр обхода каталогов по набору glob-паттернов (аналог GlobDirFilter из uv-globfilter).
class GlobDirFilter {
public:
    GlobDirFilter() = default;

    /// Создать фильтр из списка скомпилированных глобов.
    static GlobDirFilter from_globs(const std::vector<PortableGlob>& globs);

    /// Создать фильтр из строковых паттернов.
    static GlobDirFilter from_patterns(const std::vector<std::string>& patterns,
                                       PortableGlobParser mode = PortableGlobParser::Pep639);

    /// Соответствует ли файл хотя бы одному полному глобу.
    bool match_file(std::string_view path) const;
    bool match_file(const std::string& path) const { return match_file(std::string_view(path)); }
    bool match_file(const std::filesystem::path& path) const {
        return match_file(std::string_view(path.generic_string()));
    }

    /// Соответствует ли путь (файл/каталог/симлинк) хотя бы одному глобу или содержит потенциальные совпадения.
    bool match_path(std::string_view path, bool is_dir) const;
    bool match_path(const std::string& path, bool is_dir) const { return match_path(std::string_view(path), is_dir); }
    bool match_path(const std::filesystem::path& path, bool is_dir) const {
        return match_path(std::string_view(path.generic_string()), is_dir);
    }

    /// Может ли каталог или любой его потомок соответствовать хотя бы одному глобу.
    bool match_directory(std::string_view path) const;
    bool match_directory(const std::string& path) const { return match_directory(std::string_view(path)); }
    bool match_directory(const std::filesystem::path& path) const {
        return match_directory(std::string_view(path.generic_string()));
    }

    /// Количество паттернов в фильтре.
    std::size_t size() const { return globs_.size(); }
    bool empty() const { return globs_.empty(); }

private:
    std::vector<PortableGlob> globs_;
};

// ============================================================
// Совместимость со старыми API yv::globfilter
// ============================================================

/// Проверить, содержит ли строка glob-метасимволы (*, ?, [, {).
bool is_glob(std::string_view s);

/// Сопоставить строку с glob-паттерном (поддерживает *, ?, [...], {a,b}, экранирование).
bool matches(std::string_view pattern, std::string_view text);

/// Отфильтровать строки, соответствующие хотя бы одному паттерну.
std::vector<std::string> filter(const std::vector<std::string>& patterns,
                                const std::vector<std::string>& texts);

} // namespace yv::globfilter
