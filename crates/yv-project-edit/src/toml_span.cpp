// yv-project-edit/src/toml_span.cpp: format-preserving span-редактор TOML-документов.
#include "yv/project_edit.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace yv::project_edit {

namespace {

/// Обрезать пробельные символы (включая CR/LF) с обоих концов строки.
std::string_view trim_ws(std::string_view s) noexcept {
    auto is_ws = [](char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    };
    size_t b = 0;
    while (b < s.size() && is_ws(s[b])) ++b;
    size_t e = s.size();
    while (e > b && is_ws(s[e - 1])) --e;
    return s.substr(b, e - b);
}

/// Проверить, что позиция находится в начале строки (только горизонтальные пробелы слева).
bool is_line_leading(std::string_view text, size_t pos) noexcept {
    while (pos > 0 && text[pos - 1] != '\n') {
        char c = text[pos - 1];
        if (c != ' ' && c != '\t' && c != '\r') return false;
        --pos;
    }
    return true;
}

/// Найти начало строки, содержащей `pos`.
size_t line_start_of(std::string_view text, size_t pos) noexcept {
    if (pos == 0) return 0;
    size_t nl = text.rfind('\n', pos - 1);
    return nl == std::string_view::npos ? 0 : nl + 1;
}

/// Найти конец строки (позицию после '\n', либо text.size()).
size_t line_end_of(std::string_view text, size_t pos) noexcept {
    size_t nl = text.find('\n', pos);
    return nl == std::string_view::npos ? text.size() : nl + 1;
}

/// Возвратить leading whitespace строки, начинающейся в `line_start`.
std::string leading_indent(std::string_view text, size_t line_start, size_t limit) {
    size_t i = line_start;
    while (i < limit && (text[i] == ' ' || text[i] == '\t')) ++i;
    return std::string(text.substr(line_start, i - line_start));
}

/// Строковое содержимое с диапазонами кавычек и всего литерала.
struct ParsedString {
    std::string value;
    size_t quote_start{0};
    size_t quote_end{0}; // позиция сразу после закрывающей кавычки
    char quote_char{'"'};
};

/// Скорректировать открывающую кавычку: если диапазон захватил кавычку внутри
/// (например `[", "`), сдвинуть вправо и подтянуть конец.
void clamp_to_quotes(std::string& value, size_t& open_q, size_t& close_q_plus1,
                     char quote_char) noexcept {
    // Убедиться, что значение начинается после открывающей кавычки и не содержит её.
    while (!value.empty() && value.front() == quote_char) {
        value.erase(0, 1);
        ++open_q;
    }
    if (close_q_plus1 > open_q + value.size()) {
        close_q_plus1 = open_q + value.size() + 1;
    }
}

/// Разобрать строковый литерал TOML ('...' или "...") начиная с позиции `pos`.
/// Возвращает nullopt, если в `pos` не кавычка.
std::optional<ParsedString> parse_quoted_string(std::string_view text, size_t pos) {
    if (pos >= text.size()) return std::nullopt;
    char q = text[pos];
    if (q != '\'' && q != '"') return std::nullopt;
    ParsedString out;
    out.quote_start = pos;
    out.quote_char = q;
    size_t i = pos + 1;
    std::string val;
    while (i < text.size()) {
        char c = text[i];
        if (q == '"' && c == '\\' && i + 1 < text.size()) {
            ++i;
            switch (text[i]) {
            case 'n': val.push_back('\n'); break;
            case 'r': val.push_back('\r'); break;
            case 't': val.push_back('\t'); break;
            case '"': val.push_back('"'); break;
            case '\\': val.push_back('\\'); break;
            default: val.push_back(text[i]); break;
            }
            ++i;
            continue;
        }
        if (c == q) {
            out.value = std::move(val);
            out.quote_end = i + 1;
            return out;
        }
        val.push_back(c);
        ++i;
    }
    return std::nullopt;
}

/// Найти закрывающую квадратную скобку `]` с учётом строк и комментариев.
std::optional<size_t> find_matching_bracket(std::string_view text, size_t open_pos) {
    int depth = 0;
    size_t i = open_pos;
    while (i < text.size()) {
        char c = text[i];
        if (c == '"' || c == '\'') {
            char q = c;
            ++i;
            while (i < text.size()) {
                if (q == '"' && text[i] == '\\' && i + 1 < text.size()) {
                    i += 2;
                    continue;
                }
                if (text[i] == q) {
                    ++i;
                    break;
                }
                ++i;
            }
            continue;
        }
        if (c == '#') {
            size_t nl = text.find('\n', i);
            if (nl == std::string_view::npos) break;
            i = nl + 1;
            continue;
        }
        if (c == '[') {
            ++depth;
        } else if (c == ']') {
            --depth;
            if (depth == 0) return i;
        }
        ++i;
    }
    return std::nullopt;
}

/// Разобрать элементы массива в диапазоне [open+1, close).
void parse_array_elements(std::string_view text,
                          size_t open,
                          size_t close,
                          TomlArraySpan& span) {
    size_t i = open + 1;
    while (i < close) {
        // Пропустить пробелы, переносы строк, комментарии и запятые.
        while (i < close) {
            char c = text[i];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',') {
                ++i;
                continue;
            }
            if (c == '#') {
                size_t nl = text.find('\n', i);
                if (nl == std::string_view::npos || nl >= close) break;
                i = nl + 1;
                continue;
            }
            break;
        }
        if (i >= close) break;

        if (text[i] == '"' || text[i] == '\'') {
            char q = text[i];
            auto ps = parse_quoted_string(text, i);
            if (!ps.has_value() || ps->quote_end > close) {
                ++i;
                continue;
            }
            // Проверяем наличие запятой после элемента.
            size_t j = ps->quote_end;
            while (j < close && (text[j] == ' ' || text[j] == '\t' || text[j] == '\r' || text[j] == '\n')) {
                ++j;
            }
            if (j < close && text[j] == ',') {
                span.trailing_comma = true;
            }
            if (span.quote_char.empty()) {
                span.quote_char = std::string(1, q);
            }
            span.elements.push_back(ps->value);
            span.element_spans.push_back(SpanRange{ps->quote_start, ps->quote_end});
            i = ps->quote_end;
        } else {
            // Нестроковый элемент: пропустить до запятой верхнего уровня.
            while (i < close && text[i] != ',') ++i;
        }
    }
    if (span.quote_char.empty()) span.quote_char = "'";
}

/// Проверить, есть ли в диапазоне [start, end) символ '\n'.
bool contains_newline(std::string_view text, size_t start, size_t end) noexcept {
    return text.substr(start, end - start).find('\n') != std::string_view::npos;
}

} // namespace

// ============================================================================
// TomlSpanDoc
// ============================================================================

TomlSpanDoc::TomlSpanDoc(std::string raw_text, std::string_view eol)
    : text_(std::move(raw_text)), eol_(eol) {
    if (eol_.empty() || eol_ == "\n") {
        eol_ = (text_.find("\r\n") != std::string::npos) ? "\r\n" : "\n";
    }
    refresh();
}

void TomlSpanDoc::refresh() {
    sections_.clear();
    size_t pos = 0;
    bool in_ml_basic = false;
    bool in_ml_literal = false;

    while (pos < text_.size()) {
        size_t ls = pos;
        size_t le = line_end_of(text_, pos);
        std::string_view line = std::string_view(text_).substr(ls, le - ls);
        std::string_view trimmed = trim_ws(line);
        // Удалить комментарий в конце строки (если не внутри многострочной строки).
        if (!in_ml_basic && !in_ml_literal) {
            if (!trimmed.empty() && trimmed[0] == '[' && trimmed.back() == ']' &&
                trimmed.size() >= 3 && trimmed[1] != '[' &&
                trimmed.substr(0, 2) != "[[") {
                std::string name(trimmed.substr(1, trimmed.size() - 2));
                // Нормализовать пробелы вокруг точек (tool . uv -> tool.uv).
                std::string norm;
                bool prev_dot = false;
                for (char c : name) {
                    if (c == ' ' || c == '\t') continue;
                    if (c == '.') {
                        if (!norm.empty() && norm.back() != '.') norm.push_back('.');
                        prev_dot = true;
                        continue;
                    }
                    norm.push_back(c);
                    prev_dot = false;
                }
                SectionSpan sp;
                sp.name = std::move(norm);
                sp.header_start = ls;
                sp.header_end = le;
                sp.body_end = le;
                if (!sections_.empty()) {
                    sections_.back().body_end = ls;
                }
                sections_.push_back(std::move(sp));
            }
            // Отслеживать многострочные строки.
            size_t i = 0;
            while (i < line.size()) {
                if (!in_ml_basic && !in_ml_literal) {
                    if (line.substr(i, 3) == "\"\"\"") {
                        in_ml_basic = true;
                        i += 3;
                        continue;
                    }
                    if (line.substr(i, 3) == "'''") {
                        in_ml_literal = true;
                        i += 3;
                        continue;
                    }
                    if (line[i] == '#') break;
                    if (line[i] == '"' || line[i] == '\'') {
                        char q = line[i++];
                        while (i < line.size()) {
                            if (q == '"' && line[i] == '\\' && i + 1 < line.size()) {
                                i += 2;
                                continue;
                            }
                            if (line[i] == q) { ++i; break; }
                            ++i;
                        }
                        continue;
                    }
                    ++i;
                } else if (in_ml_basic) {
                    if (line[i] == '\\' && i + 1 < line.size()) { i += 2; continue; }
                    if (line.substr(i, 3) == "\"\"\"") {
                        in_ml_basic = false;
                        i += 3;
                        continue;
                    }
                    ++i;
                } else {
                    if (line.substr(i, 3) == "'''") {
                        in_ml_literal = false;
                        i += 3;
                        continue;
                    }
                    ++i;
                }
            }
        } else {
            // Внутри многострочной строки ищем закрытие.
            size_t i = 0;
            while (i < line.size()) {
                if (in_ml_basic) {
                    if (line[i] == '\\' && i + 1 < line.size()) { i += 2; continue; }
                    if (line.substr(i, 3) == "\"\"\"") {
                        in_ml_basic = false;
                        i += 3;
                        continue;
                    }
                    ++i;
                } else {
                    if (line.substr(i, 3) == "'''") {
                        in_ml_literal = false;
                        i += 3;
                        continue;
                    }
                    ++i;
                }
            }
        }
        pos = le;
    }
    if (!sections_.empty()) {
        sections_.back().body_end = text_.size();
    }
}

std::optional<TomlSpanDoc::SectionSpan> TomlSpanDoc::find_section(
    std::string_view name) const {
    for (const auto& sp : sections_) {
        if (sp.name == name) return sp;
    }
    return std::nullopt;
}

TomlSpanDoc::SectionBounds TomlSpanDoc::locate_section(std::string_view name) const {
    SectionBounds bounds;
    if (name.empty()) {
        // Корневая область — от начала документа до первого заголовка таблицы.
        bounds.header_line_start = 0;
        bounds.header_line_end = 0;
        bounds.body_start = 0;
        bounds.body_end = sections_.empty() ? text_.size() : sections_[0].header_start;
        bounds.exists = true;
        return bounds;
    }
    for (const auto& sp : sections_) {
        if (sp.name == name) {
            bounds.header_line_start = sp.header_start;
            bounds.header_line_end = sp.header_end;
            bounds.body_start = sp.header_end;
            bounds.body_end = sp.body_end;
            bounds.exists = true;
            return bounds;
        }
    }
    return bounds;
}

std::optional<TomlArraySpan> TomlSpanDoc::parse_array_at(std::string_view section,
                                                         std::string_view key,
                                                         size_t key_start,
                                                         size_t eq_pos) const {
    size_t open = text_.find('[', eq_pos);
    if (open == std::string::npos) return std::nullopt;
    auto close = find_matching_bracket(text_, open);
    if (!close.has_value()) return std::nullopt;

    TomlArraySpan arr;
    arr.section = std::string(section);
    arr.key = std::string(key);
    arr.bracket_range = SpanRange{open, *close + 1};
    arr.full_decl = SpanRange{key_start, *close + 1};
    arr.multiline = contains_newline(text_, open, *close + 1);
    arr.on_single_line = !arr.multiline;
    // Если объявление находится внутри inline-таблицы (перед ключом есть '{' в той же строке).
    size_t ls = line_start_of(text_, key_start);
    std::string_view line_prefix = std::string_view(text_).substr(ls, key_start - ls);
    if (line_prefix.find('{') != std::string_view::npos) {
        arr.on_single_line = true;
    }
    if (arr.multiline) {
        // Определить EOL в диапазоне массива.
        size_t nl = text_.find('\n', open);
        if (nl != std::string::npos && nl < *close) {
            arr.eol = (nl > 0 && text_[nl - 1] == '\r') ? "\r\n" : "\n";
        } else {
            arr.eol = eol_;
        }
    } else {
        arr.eol = eol_;
    }

    parse_array_elements(text_, open, *close, arr);

    // Определить отступ многострочного массива из первой строки в диапазоне.
    if (arr.multiline) {
        size_t nl = text_.find('\n', open);
        if (nl != std::string::npos && nl + 1 < *close) {
            arr.indent = leading_indent(text_, nl + 1, *close);
        }
        if (arr.indent.empty()) arr.indent = "    ";
    }
    return arr;
}

std::optional<TomlSpanDoc::StringValueSpan> TomlSpanDoc::find_string(
    std::string_view section, std::string_view key) const {
    auto bounds = locate_section(section);
    if (!bounds.exists) return std::nullopt;

    size_t pos = bounds.body_start;
    while (pos < bounds.body_end) {
        size_t ls = pos;
        size_t le = line_end_of(text_, pos);
        if (le > bounds.body_end) le = bounds.body_end;
        std::string_view line = std::string_view(text_).substr(ls, le - ls);
        std::string_view trimmed = trim_ws(line);
        if (!trimmed.empty() && trimmed[0] != '#') {
            size_t key_pos = ls + (line.find(trimmed[0]));
            if (trimmed.substr(0, key.size()) == key) {
                size_t after = key_pos + key.size();
                while (after < le && (text_[after] == ' ' || text_[after] == '\t')) ++after;
                if (after < le && text_[after] == '=') {
                    size_t val_pos = after + 1;
                    while (val_pos < le && (text_[val_pos] == ' ' || text_[val_pos] == '\t')) {
                        ++val_pos;
                    }
                    auto ps = parse_quoted_string(text_, val_pos);
                    if (ps.has_value()) {
                        StringValueSpan out;
                        out.value = ps->value;
                        out.value_span = SpanRange{ps->quote_start, ps->quote_end};
                        out.decl_span = SpanRange{key_pos, ps->quote_end};
                        return out;
                    }
                }
            }
        }
        pos = le;
    }
    return std::nullopt;
}

std::optional<TomlArraySpan> TomlSpanDoc::find_array(std::string_view section,
                                                     std::string_view key) const {
    auto bounds = locate_section(section);
    if (!bounds.exists) return std::nullopt;

    size_t pos = bounds.body_start;
    while (pos < bounds.body_end) {
        size_t ls = pos;
        size_t le = line_end_of(text_, pos);
        if (le > bounds.body_end) le = bounds.body_end;
        std::string_view line = std::string_view(text_).substr(ls, le - ls);
        std::string_view trimmed = trim_ws(line);
        if (!trimmed.empty() && trimmed[0] != '#') {
            size_t lead = line.find(trimmed[0]);
            size_t key_pos = ls + lead;
            if (trimmed.substr(0, key.size()) == key) {
                size_t after = key_pos + key.size();
                while (after < le && (text_[after] == ' ' || text_[after] == '\t')) ++after;
                if (after < le && text_[after] == '=') {
                    size_t after_eq = after + 1;
                    while (after_eq < le &&
                           (text_[after_eq] == ' ' || text_[after_eq] == '\t')) {
                        ++after_eq;
                    }
                    if (after_eq < text_.size() && text_[after_eq] == '[') {
                        return parse_array_at(section, key, key_pos, after_eq);
                    }
                }
            }
        }
        pos = le;
    }
    return std::nullopt;
}

TomlSpanDoc::SectionBounds TomlSpanDoc::ensure_section(std::string_view section) {
    auto bounds = locate_section(section);
    if (bounds.exists) return bounds;

    if (!text_.empty() && text_.back() != '\n') {
        text_.append(eol_);
    }
    if (!text_.empty() && text_.size() >= eol_.size() * 2) {
        // Добавить пустую строку перед новой секцией, если её ещё нет.
        std::string double_eol = eol_ + eol_;
        if (text_.size() < double_eol.size() ||
            text_.compare(text_.size() - double_eol.size(), double_eol.size(), double_eol) != 0) {
            text_.append(eol_);
        }
    }
    text_.append("[");
    text_.append(section);
    text_.append("]");
    text_.append(eol_);
    refresh();
    return locate_section(section);
}

void TomlSpanDoc::insert_into_multiline_array(const TomlArraySpan& arr,
                                              std::string_view element,
                                              std::optional<size_t> replace_index) {
    if (replace_index.has_value() && *replace_index < arr.element_spans.size()) {
        const auto& sp = arr.element_spans[*replace_index];
        std::string formatted = format_toml_string(element, arr.quote_char[0]);
        text_.replace(sp.start, sp.length(), formatted);
        refresh();
        return;
    }

    size_t close_bracket = arr.bracket_range.end - 1;
    size_t close_line_start = line_start_of(text_, close_bracket);
    std::string close_line = std::string(std::string_view(text_).substr(
        close_line_start, line_end_of(text_, close_line_start) - close_line_start));
    bool close_on_own_line =
        trim_ws(std::string_view(close_line).substr(
            0, close_line.find('\n') == std::string::npos ? close_line.size()
                                                           : close_line.find('\n'))) == "]";

    std::string formatted = format_toml_string(element, arr.quote_char[0]);
    std::string indent = arr.indent.empty() ? "    " : arr.indent;

    if (close_on_own_line) {
        // Проверяем, есть ли запятая после последнего элемента.
        bool has_comma_after_last = false;
        if (!arr.element_spans.empty()) {
            size_t last_end = arr.element_spans.back().end;
            for (size_t i = last_end; i < close_bracket; ++i) {
                if (text_[i] == ',') {
                    has_comma_after_last = true;
                    break;
                }
                if (text_[i] == '#') break;
            }
        } else {
            // В массиве ещё нет запятой перед закрывающей скобкой.
            has_comma_after_last = true;
        }

        std::string insertion = indent + formatted + "," + arr.eol;
        if (!arr.element_spans.empty() && !has_comma_after_last) {
            size_t last_end = arr.element_spans.back().end;
            text_.insert(last_end, ",");
            close_line_start += 1;
        }
        text_.insert(close_line_start, insertion);
        refresh();
    } else {
        // Закрывающая скобка на той же строке, что и элементы — переводим в многострочный вид.
        std::string inner;
        for (const auto& e : arr.elements) {
            inner += arr.eol + indent + format_toml_string(e, arr.quote_char[0]) + ",";
        }
        inner += arr.eol + indent + formatted + "," + arr.eol;
        // Заменить всё внутри [ ... ].
        size_t open = arr.bracket_range.start;
        size_t close = arr.bracket_range.end - 1;
        text_.replace(open + 1, close - open - 1, inner);
        refresh();
    }
}

void TomlSpanDoc::edit_inline_array(const TomlArraySpan& arr,
                                    std::string_view element,
                                    std::optional<size_t> replace_index) {
    char q = arr.quote_char.empty() ? '\'' : arr.quote_char[0];
    std::string formatted = format_toml_string(element, q);

    if (replace_index.has_value() && *replace_index < arr.element_spans.size()) {
        const auto& sp = arr.element_spans[*replace_index];
        text_.replace(sp.start, sp.length(), formatted);
        refresh();
        return;
    }

    size_t open = arr.bracket_range.start;
    size_t close = arr.bracket_range.end - 1;
    if (arr.elements.empty()) {
        text_.insert(close, formatted);
    } else {
        text_.insert(close, ", " + formatted);
    }
    refresh();
}

void TomlSpanDoc::create_array(std::string_view section,
                               std::string_view key,
                               std::string_view element,
                               bool multiline) {
    auto bounds = ensure_section(section);
    // Найти позицию вставки: конец тела секции.
    // Если перед body_end есть пустые строки, вставляем в конец последней непустой строки.
    size_t insert_pos = bounds.body_end;
    if (!text_.empty() && insert_pos > 0 && text_[insert_pos - 1] != '\n') {
        text_.append(eol_);
        insert_pos = text_.size();
    }

    char q = '\'';
    std::string formatted = format_toml_string(element, q);
    std::string arr_text;
    std::string k(key);
    if (multiline) {
        arr_text = k + " = [" + eol_ + "    " + formatted + "," + eol_ + "]" + eol_;
    } else {
        arr_text = k + " = [" + formatted + "]" + eol_;
    }
    text_.insert(insert_pos, arr_text);
    refresh();
}

ArrayEdit TomlSpanDoc::add_or_update_array_element(
    std::string_view section,
    std::string_view key,
    std::string_view element,
    std::optional<size_t> replace_index,
    bool prefer_multiline) {
    auto arr = find_array(section, key);
    if (!arr.has_value()) {
        create_array(section, key, element, prefer_multiline);
        auto created = find_array(section, key);
        size_t idx = 0;
        if (created.has_value() && !created->elements.empty()) {
            idx = created->elements.size() - 1;
        }
        return ArrayEdit{ArrayEdit::Kind::Add, idx};
    }

    if (arr->multiline) {
        insert_into_multiline_array(*arr, element, replace_index);
    } else {
        edit_inline_array(*arr, element, replace_index);
    }

    if (replace_index.has_value()) {
        return ArrayEdit{ArrayEdit::Kind::Update, *replace_index};
    }
    auto updated = find_array(section, key);
    size_t idx = updated.has_value() && !updated->elements.empty()
                     ? updated->elements.size() - 1
                     : 0;
    return ArrayEdit{ArrayEdit::Kind::Add, idx};
}

bool TomlSpanDoc::remove_array_element_at(std::string_view section,
                                          std::string_view key,
                                          size_t index) {
    auto arr = find_array(section, key);
    if (!arr.has_value() || index >= arr->element_spans.size()) {
        return false;
    }

    if (arr->multiline) {
        const auto& sp = arr->element_spans[index];
        size_t ls = line_start_of(text_, sp.start);
        size_t le = line_end_of(text_, sp.end);
        // Проверить, что строка содержит только этот элемент (и возможно запятую/комментарий).
        std::string_view before = std::string_view(text_).substr(ls, sp.start - ls);
        bool only_ws_before = trim_ws(before).empty();
        if (only_ws_before) {
            text_.erase(ls, le - ls);
            refresh();
            return true;
        }
    }

    // Удаление части inline-строки (диапазон sp уже включает кавычки).
    const auto& sp = arr->element_spans[index];
    size_t erase_start = sp.start;
    size_t erase_end = sp.end;
    // Захватить следующую запятую и пробелы после неё.
    size_t after = erase_end;
    while (after < text_.size() && (text_[after] == ' ' || text_[after] == '\t')) ++after;
    if (after < text_.size() && text_[after] == ',') {
        ++after;
        while (after < text_.size() && (text_[after] == ' ' || text_[after] == '\t')) ++after;
        text_.erase(erase_start, after - erase_start);
    } else {
        // Удаляем последний элемент: снимаем запятую перед ним.
        size_t before = erase_start;
        while (before > 0 && (text_[before - 1] == ' ' || text_[before - 1] == '\t')) --before;
        if (before > 0 && text_[before - 1] == ',') {
            --before;
            text_.erase(before, erase_end - before);
        } else {
            text_.erase(erase_start, erase_end - erase_start);
        }
    }
    refresh();
    return true;
}

void TomlSpanDoc::set_string_value(std::string_view section,
                                   std::string_view key,
                                   std::string_view value) {
    auto existing = find_string(section, key);
    if (existing.has_value()) {
        char q = text_[existing->value_span.start];
        std::string formatted = format_toml_string(value, q);
        text_.replace(existing->value_span.start, existing->value_span.length(), formatted);
        refresh();
        return;
    }
    set_raw_value(section, key, format_toml_string(value, '\''));
}

void TomlSpanDoc::set_raw_value(std::string_view section,
                                std::string_view key,
                                std::string_view raw_value) {
    auto bounds = ensure_section(section);
    size_t pos = bounds.body_start;
    while (pos < bounds.body_end) {
        size_t ls = pos;
        size_t le = line_end_of(text_, pos);
        if (le > bounds.body_end) le = bounds.body_end;
        std::string_view line = std::string_view(text_).substr(ls, le - ls);
        std::string_view trimmed = trim_ws(line);
        if (!trimmed.empty() && trimmed[0] != '#') {
            size_t lead = line.find(trimmed[0]);
            size_t key_pos = ls + lead;
            if (trimmed.substr(0, key.size()) == key) {
                size_t after = key_pos + key.size();
                while (after < le && (text_[after] == ' ' || text_[after] == '\t')) ++after;
                if (after < le && text_[after] == '=') {
                    size_t val_start = after + 1;
                    while (val_start < le &&
                           (text_[val_start] == ' ' || text_[val_start] == '\t')) {
                        ++val_start;
                    }
                    // Определить конец значения с учётом строк и комментария `#`.
                    size_t val_end = le;
                    if (val_end > val_start && text_[val_end - 1] == '\n') --val_end;
                    if (val_end > val_start && text_[val_end - 1] == '\r') --val_end;
                    {
                        size_t scan = val_start;
                        bool in_single = false;
                        bool in_double = false;
                        while (scan < val_end) {
                            char ch = text_[scan];
                            if (in_double) {
                                if (ch == '\\' && scan + 1 < val_end) {
                                    scan += 2;
                                    continue;
                                }
                                if (ch == '"') in_double = false;
                            } else if (in_single) {
                                if (ch == '\'') in_single = false;
                            } else {
                                if (ch == '"') in_double = true;
                                else if (ch == '\'') in_single = true;
                                else if (ch == '#') {
                                    val_end = scan;
                                    break;
                                }
                            }
                            ++scan;
                        }
                        while (val_end > val_start &&
                               (text_[val_end - 1] == ' ' || text_[val_end - 1] == '\t')) {
                            --val_end;
                        }
                    }
                    text_.replace(val_start, val_end - val_start, raw_value);
                    refresh();
                    return;
                }
            }
        }
        pos = le;
    }

    // Ключ не найден — добавляем в конец секции.
    size_t insert_pos = bounds.body_end;
    if (!text_.empty() && insert_pos > 0 && text_[insert_pos - 1] != '\n') {
        text_.append(eol_);
        insert_pos = text_.size();
    }
    std::string decl = std::string(key) + " = " + std::string(raw_value) + eol_;
    text_.insert(insert_pos, decl);
    refresh();
}

} // namespace yv::project_edit
