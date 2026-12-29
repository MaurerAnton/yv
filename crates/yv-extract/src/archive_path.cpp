#include "yv/extract.hpp"
#include "yv/static.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>

namespace yv::extract {

namespace {

bool is_forbidden_control_codepoint(uint32_t cp) {
    // Соответствует классу \p{C} (Other) в Unicode: Cc, Cf, Cs, Co, Cn.
    if (cp <= 0x1F || (cp >= 0x7F && cp <= 0x9F)) return true;  // C0/C1 control
    if (cp == 0x200B || cp == 0x200C || cp == 0x200D || cp == 0xFEFF) return true;  // Zero-width / BOM (Cf)
    if (cp >= 0x200E && cp <= 0x200F) return true;
    if (cp >= 0x202A && cp <= 0x202E) return true;
    if (cp >= 0x2060 && cp <= 0x206F) return true;
    if (cp >= 0xD800 && cp <= 0xF8FF) return true;  // Surrogates / Private use
    if (cp >= 0xFFF9 && cp <= 0xFFFB) return true;
    if (cp >= 0xE0000 && cp <= 0xE007F) return true;
    return false;
}

bool is_printable_ascii(std::string_view s) {
    for (unsigned char b : s) {
        if (b < 0x20 || b > 0x7E) return false;
    }
    return true;
}

// Декодировать один UTF-8 кодпойнт; вернуть количество байт (0 при ошибке).
std::size_t decode_utf8(const std::string& s, std::size_t pos, uint32_t& cp) {
    unsigned char b0 = static_cast<unsigned char>(s[pos]);
    if (b0 < 0x80) {
        cp = b0;
        return 1;
    }
    if ((b0 & 0xE0) == 0xC0 && pos + 1 < s.size()) {
        cp = ((b0 & 0x1Fu) << 6) | (static_cast<unsigned char>(s[pos + 1]) & 0x3Fu);
        return 2;
    }
    if ((b0 & 0xF0) == 0xE0 && pos + 2 < s.size()) {
        cp = ((b0 & 0x0Fu) << 12)
           | ((static_cast<unsigned char>(s[pos + 1]) & 0x3Fu) << 6)
           | (static_cast<unsigned char>(s[pos + 2]) & 0x3Fu);
        return 3;
    }
    if ((b0 & 0xF8) == 0xF0 && pos + 3 < s.size()) {
        cp = ((b0 & 0x07u) << 18)
           | ((static_cast<unsigned char>(s[pos + 1]) & 0x3Fu) << 12)
           | ((static_cast<unsigned char>(s[pos + 2]) & 0x3Fu) << 6)
           | (static_cast<unsigned char>(s[pos + 3]) & 0x3Fu);
        return 4;
    }
    cp = 0xFFFD;
    return 1;
}

bool is_windows_drive_prefix(std::string_view comp) {
    // Буква диска + ':' (например, "C:" или "C:module.py")
    return comp.size() >= 2 && std::isalpha(static_cast<unsigned char>(comp[0])) && comp[1] == ':';
}

} // namespace

void validate_archive_member_name(std::string_view name) {
    if (name.empty()) {
        throw ExtractError(ExtractError::Kind::EmptyFilename,
                           "Archive contains a file with an empty filename");
    }
    if (is_printable_ascii(name)) {
        return;
    }
    std::string s(name);
    std::string sanitized;
    sanitized.reserve(s.size());
    bool had_forbidden = false;
    std::size_t i = 0;
    while (i < s.size()) {
        uint32_t cp = 0;
        std::size_t n = decode_utf8(s, i, cp);
        if (is_forbidden_control_codepoint(cp)) {
            sanitized += "\xEF\xBF\xBD";  // U+FFFD
            had_forbidden = true;
        } else {
            sanitized.append(s, i, n);
        }
        i += n;
    }
    if (had_forbidden) {
        throw ExtractError(ExtractError::Kind::UnacceptableFilename,
                           "Archive contains unacceptable filename: " + sanitized,
                           sanitized);
    }
}

bool insecure_no_validate() {
    const char* env_val = std::getenv(yv::statics::EnvVars::UV_INSECURE_NO_ZIP_VALIDATION.data());
    if (!env_val || env_val[0] == '\0') {
        env_val = std::getenv("YV_INSECURE_NO_ZIP_VALIDATION");
    }
    if (!env_val || env_val[0] == '\0') return false;
    std::string lower;
    for (const char* p = env_val; *p; ++p) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
    }
    return lower == "y" || lower == "yes" || lower == "t" || lower == "true"
        || lower == "on" || lower == "1";
}

std::optional<SanitizedArchivePath> SanitizedArchivePath::from_archive_member(std::string_view file_name) {
    validate_archive_member_name(file_name);

    // Отклоняем абсолютные пути (начинающиеся с '/' или '\') и UNC/verbatim пути
    if (!file_name.empty() && (file_name.front() == '/' || file_name.front() == '\\')) {
        return std::nullopt;
    }
    // Проверяем префикс диска Windows (например, "C:...") до и после нормализации
    if (is_windows_drive_prefix(file_name)) {
        return std::nullopt;
    }

    // Разбиваем по '/' и '\' (обе платформы для безопасности)
    std::vector<std::string_view> components;
    std::size_t start = 0;
    while (start <= file_name.size()) {
        std::size_t sep = file_name.find_first_of("/\\", start);
        std::string_view part = (sep == std::string_view::npos)
            ? file_name.substr(start)
            : file_name.substr(start, sep - start);
        if (part.empty() || part == ".") {
            // пропускаем
        } else if (part == "..") {
            if (components.empty()) {
                return std::nullopt;  // выход за пределы корня
            }
            components.pop_back();
        } else {
            if (is_windows_drive_prefix(part)) {
                return std::nullopt;
            }
            components.push_back(part);
        }
        if (sep == std::string_view::npos) break;
        start = sep + 1;
    }

    if (components.empty()) {
        // Путь нормализовался в "." (например, "./" или "a/..")
        return std::nullopt;
    }

    fs::path result;
    for (std::string_view comp : components) {
        result /= fs::path(std::string(comp));
    }

    // Финальная проверка: путь должен быть относительным и не иметь абсолютного корня
    if (result.is_absolute() || result.has_root_path()) {
        return std::nullopt;
    }
    return SanitizedArchivePath(std::move(result));
}

bool is_symlink_target_safe(const fs::path& symlink_rel_path,
                            std::string_view target,
                            const fs::path& /*dest_root*/) {
    if (target.empty()) return false;
    // Абсолютные цели симлинков всегда ведут за пределы каталога распаковки
    if (target.front() == '/' || target.front() == '\\') return false;
    if (is_windows_drive_prefix(target)) return false;

    // Нормализуем путь симлинка (директория его расположения) + цель
    std::vector<std::string> stack;
    fs::path parent = symlink_rel_path.parent_path();
    for (const auto& part : parent) {
        std::string s = part.string();
        if (!s.empty() && s != ".") stack.push_back(s);
    }

    std::size_t start = 0;
    while (start <= target.size()) {
        std::size_t sep = target.find_first_of("/\\", start);
        std::string_view comp = (sep == std::string_view::npos)
            ? target.substr(start)
            : target.substr(start, sep - start);
        if (comp.empty() || comp == ".") {
            // пропуск
        } else if (comp == "..") {
            if (stack.empty()) {
                return false;  // симлинк выходит за пределы dest_root
            }
            stack.pop_back();
        } else {
            stack.emplace_back(comp);
        }
        if (sep == std::string_view::npos) break;
        start = sep + 1;
    }
    return true;
}

} // namespace yv::extract
