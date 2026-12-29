// Реализация POSIX-снятия кавычек и разбиения строк (порт uv-requirements-txt/src/shquote.rs).

#include "yv/requirements_txt.hpp"

#include <cctype>
#include <string>
#include <vector>

namespace yv::requirements_txt {

namespace {

// Обработка одинарных кавычек: внутри одинарных кавычек экранирование не действует.
bool unquote_open_single(std::string& acc, std::string_view source, std::size_t& pos) {
    while (pos < source.size()) {
        char ch = source[pos++];
        if (ch == '\'') {
            return true;
        }
        acc.push_back(ch);
    }
    return false;  // незакрытая одинарная кавычка
}

// Обработка двойных кавычек: поддерживаются \", \\, \$, \n и перенос строки.
bool unquote_open_double(std::string& acc, std::string_view source, std::size_t& pos) {
    while (pos < source.size()) {
        char ch = source[pos++];
        if (ch == '"') {
            return true;
        }
        if (ch == '\\') {
            if (pos >= source.size()) {
                return false;
            }
            char esc_ch = source[pos++];
            if (esc_ch == '"' || esc_ch == '\\' || esc_ch == '$' || esc_ch == '\n') {
                acc.push_back(esc_ch);
            } else {
                acc.push_back('\\');
                acc.push_back(esc_ch);
            }
            continue;
        }
        acc.push_back(ch);
    }
    return false;  // незакрытая двойная кавычка
}

// Экранирование вне кавычек: `\<NL>` сворачивается, иначе следующий символ берётся буквально.
void unquote_open_escape(std::string& acc, std::string_view source, std::size_t& pos) {
    if (pos < source.size()) {
        char esc_ch = source[pos++];
        if (esc_ch != '\n') {
            acc.push_back(esc_ch);
        }
    }
}

} // namespace

std::string UnquoteError::to_string() const {
    std::string msg = (kind == Kind::UnterminatedSingleQuote)
                          ? "Unterminated single quote"
                          : "Unterminated double quote";
    msg += " at byte ";
    msg += std::to_string(byte_cursor);
    return msg;
}

std::optional<std::string> RequirementsTxt::unquote(std::string_view source, UnquoteError* err) {
    // Быстрый путь: если нет кавычек и обратных слэшей, снятие кавычек не требуется.
    bool needs_unquote = false;
    for (char ch : source) {
        if (ch == '\'' || ch == '"' || ch == '\\') {
            needs_unquote = true;
            break;
        }
    }
    if (!needs_unquote) {
        return std::nullopt;
    }

    std::string acc;
    acc.reserve(source.size());
    std::size_t pos = 0;

    while (pos < source.size()) {
        std::size_t next_pos = pos;
        char ch = source[pos++];
        if (ch == '\'') {
            if (!unquote_open_single(acc, source, pos)) {
                if (err) {
                    err->kind = UnquoteError::Kind::UnterminatedSingleQuote;
                    err->char_cursor = next_pos;
                    err->byte_cursor = next_pos;
                }
                return std::nullopt;
            }
        } else if (ch == '"') {
            if (!unquote_open_double(acc, source, pos)) {
                if (err) {
                    err->kind = UnquoteError::Kind::UnterminatedDoubleQuote;
                    err->char_cursor = next_pos;
                    err->byte_cursor = next_pos;
                }
                return std::nullopt;
            }
        } else if (ch == '\\') {
            unquote_open_escape(acc, source, pos);
        } else {
            acc.push_back(ch);
        }
    }

    return acc;
}

std::vector<std::string> split_shell_tokens(std::string_view line) {
    std::vector<std::string> tokens;
    std::size_t i = 0;
    const std::size_t n = line.size();

    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(line[i]))) {
            ++i;
        }
        if (i >= n) {
            break;
        }
        std::string token;
        bool in_single = false;
        bool in_double = false;
        while (i < n) {
            char ch = line[i];
            if (in_single) {
                if (ch == '\'') {
                    in_single = false;
                } else {
                    token.push_back(ch);
                }
                ++i;
                continue;
            }
            if (in_double) {
                if (ch == '"') {
                    in_double = false;
                    ++i;
                } else if (ch == '\\' && i + 1 < n) {
                    char next = line[i + 1];
                    if (next == '"' || next == '\\' || next == '$') {
                        token.push_back(next);
                        i += 2;
                    } else {
                        token.push_back(ch);
                        ++i;
                    }
                } else {
                    token.push_back(ch);
                    ++i;
                }
                continue;
            }
            if (std::isspace(static_cast<unsigned char>(ch))) {
                break;
            }
            if (ch == '\'') {
                in_single = true;
                ++i;
            } else if (ch == '"') {
                in_double = true;
                ++i;
            } else if (ch == '\\' && i + 1 < n) {
                char next = line[i + 1];
                if (next == '\n') {
                    i += 2;
                } else {
                    token.push_back(next);
                    i += 2;
                }
            } else {
                token.push_back(ch);
                ++i;
            }
        }
        tokens.push_back(std::move(token));
    }

    return tokens;
}

} // namespace yv::requirements_txt
