// yv-scripts/src/pep723.cpp: строгий разбор блоков PEP 723, TOML-метаданных и сериализация.
#include "yv/scripts.hpp"
#include "yv/normalize.hpp"

#include <toml.hpp>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace yv::scripts {

namespace {

/// Разбить текст на строки (удаляя завершающий '\r' в CRLF).
std::vector<std::string_view> split_lines(std::string_view text) {
    std::vector<std::string_view> lines;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) {
            std::string_view line = text.substr(pos);
            if (!line.empty() && line.back() == '\r') {
                line.remove_suffix(1);
            }
            lines.push_back(line);
            break;
        }
        std::string_view line = text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        lines.push_back(line);
        pos = nl + 1;
    }
    return lines;
}

/// Проверить, является ли строка допустимым именем типа блока PEP 723
/// (`[a-zA-Z0-9-]+`).
bool is_valid_block_type(std::string_view type) noexcept {
    if (type.empty()) return false;
    for (unsigned char ch : type) {
        if (!(std::isalnum(ch) || ch == '-')) return false;
    }
    return true;
}

/// Проверить, является ли строка началом закрытия `# ///` с хвостовым мусором.
bool is_unclosed_trailing(std::string_view line) noexcept {
    return line.size() >= 3 && line.substr(0, 3) == "///" && line != "///";
}

/// Прочитать строковое значение из TOML-узла.
std::optional<std::string> toml_as_string(const ::toml::value& v) {
    if (v.is_string()) {
        return v.as_string().str;
    }
    return std::nullopt;
}

/// Извлечь список строк из массива TOML.
std::vector<std::string> toml_as_string_array(const ::toml::value& v) {
    std::vector<std::string> out;
    if (v.is_array()) {
        for (const auto& item : v.as_array()) {
            if (item.is_string()) {
                out.push_back(item.as_string().str);
            }
        }
    }
    return out;
}

/// Преобразовать TOML-значение в компактное TOML-представление для tool_uv_raw.
std::string serialize_toml_value(const ::toml::value& v) {
    if (v.is_string()) {
        return "\"" + v.as_string().str + "\"";
    }
    if (v.is_integer()) {
        return std::to_string(v.as_integer());
    }
    if (v.is_floating()) {
        std::ostringstream oss;
        oss << v.as_floating();
        return oss.str();
    }
    if (v.is_boolean()) {
        return v.as_boolean() ? "true" : "false";
    }
    if (v.is_array()) {
        std::ostringstream oss;
        oss << "[";
        const auto& arr = v.as_array();
        for (size_t i = 0; i < arr.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << serialize_toml_value(arr[i]);
        }
        oss << "]";
        return oss.str();
    }
    if (v.is_table()) {
        std::ostringstream oss;
        bool first = true;
        for (const auto& [k, val] : v.as_table()) {
            if (!first) oss << ", ";
            first = false;
            oss << k << " = " << serialize_toml_value(val);
        }
        return "{" + oss.str() + "}";
    }
    return "";
}

} // namespace

// ============================================================================
// ScriptTag::parse
// ============================================================================

Pep723Result<std::optional<ScriptTag>> ScriptTag::parse(std::string_view contents) {
    // Ищем открывающий маркер `# /// script`.
    constexpr std::string_view opening = "# /// script";
    size_t index = contents.find(opening);
    if (index == std::string_view::npos) {
        return std::optional<ScriptTag>(std::nullopt);
    }

    // Открывающий маркер должен быть в начале файла или сразу после перевода строки.
    if (!(index == 0 || contents[index - 1] == '\n' || contents[index - 1] == '\r')) {
        return std::optional<ScriptTag>(std::nullopt);
    }

    std::string prelude(contents.substr(0, index));
    std::string_view rest = contents.substr(index);
    auto all_lines = split_lines(rest);
    if (all_lines.empty()) {
        return std::optional<ScriptTag>(std::nullopt);
    }

    // Первая строка должна быть ТОЧНО `# /// script`.
    if (all_lines[0] != opening) {
        return std::optional<ScriptTag>(std::nullopt);
    }

    // Собираем строки содержимого блока, снимая префикс `#` или `# `.
    // Каждая строка между открытием и закрытием ДОЛЖНА начинаться с `#`,
    // а если после `#` есть символы — сразу за `#` обязан следовать пробел.
    std::vector<std::string> toml_lines;
    for (size_t i = 1; i < all_lines.size(); ++i) {
        std::string_view line = all_lines[i];
        if (line.empty() || line[0] != '#') {
            break;
        }
        std::string_view after_hash = line.substr(1);
        if (after_hash.empty()) {
            toml_lines.emplace_back("");
            continue;
        }
        if (after_hash[0] != ' ') {
            break;
        }
        toml_lines.emplace_back(after_hash.substr(1));
    }

    // Ищем закрывающий маркер `# ///` с конца (последнее вхождение имеет приоритет).
    bool has_trailing_content = false;
    std::optional<size_t> closing_index;
    for (size_t i = toml_lines.size(); i > 0; --i) {
        const std::string& line = toml_lines[i - 1];
        if (line == "///") {
            closing_index = i;
            break;
        }
        if (is_unclosed_trailing(line)) {
            has_trailing_content = true;
        }
    }

    if (!closing_index.has_value()) {
        if (has_trailing_content) {
            return Pep723Error(
                Pep723ErrorKind::UnclosedBlockTrailingContent,
                "An opening tag (`# /// script`) was found, but the closing tag "
                "(`# ///`) has trailing content. Remove the trailing content so the "
                "line is exactly `# ///`.");
        }
        return Pep723Error(
            Pep723ErrorKind::UnclosedBlock,
            "An opening tag (`# /// script`) was found without a closing tag (`# ///`). "
            "Ensure that every line between the opening and closing tags (including "
            "empty lines) starts with a leading `#`.");
    }

    size_t idx = *closing_index;
    // Отбрасываем строки после закрывающего `# ///` (они могут быть `#`-комментариями).
    toml_lines.resize(idx - 1);

    // Postlude — все строки исходного скрипта после закрывающей строки блока.
    // В all_lines индекс 0 — `# /// script`, 1..idx-1 — внутренние, idx — `# ///`.
    std::string postlude;
    if (idx + 1 < all_lines.size()) {
        std::ostringstream post_oss;
        for (size_t i = idx + 1; i < all_lines.size(); ++i) {
            post_oss << all_lines[i] << "\n";
        }
        postlude = post_oss.str();
    }

    // Проверяем postlude на наличие второго полного блока `# /// script ... # ///`.
    // Вложенный `# /// script` внутри другого блока (например, `# /// other`)
    // не является дубликатом, поэтому используем общий курсор строк (как в апстриме).
    auto post_lines = split_lines(postlude);
    size_t i = 0;
    while (i < post_lines.size()) {
        std::string_view line = post_lines[i];
        ++i;
        if (line.size() <= 6 || line.substr(0, 6) != "# /// ") {
            continue;
        }
        std::string_view block_type = line.substr(6);
        if (!is_valid_block_type(block_type)) {
            continue;
        }
        bool is_script_block = (block_type == "script");
        bool is_closed = false;
        while (i < post_lines.size()) {
            std::string_view inner = post_lines[i];
            ++i;
            if (inner.empty() || inner[0] != '#') {
                break;
            }
            std::string_view after = inner.substr(1);
            if (!(after.empty() || after[0] == ' ')) {
                break;
            }
            if (inner == "# ///") {
                if (i >= post_lines.size()) {
                    is_closed = true;
                    break;
                }
                std::string_view next = post_lines[i];
                if (next.empty() || next[0] != '#') {
                    is_closed = true;
                    break;
                }
                std::string_view next_after = next.substr(1);
                if (!(next_after.empty() || next_after[0] == ' ')) {
                    is_closed = true;
                    break;
                }
            }
        }
        if (is_script_block && is_closed) {
            return Pep723Error(
                Pep723ErrorKind::MultipleBlocks,
                "The script contains multiple PEP 723 metadata blocks");
        }
    }

    std::ostringstream meta_oss;
    for (const auto& l : toml_lines) {
        meta_oss << l << "\n";
    }

    ScriptTag tag;
    tag.prelude = std::move(prelude);
    tag.metadata = meta_oss.str();
    tag.postlude = std::move(postlude);
    return std::optional<ScriptTag>(std::move(tag));
}

// ============================================================================
// Вспомогательные функции сериализации и имени зависимости
// ============================================================================

std::string serialize_metadata(std::string_view metadata_toml) {
    std::ostringstream oss;
    oss << "# /// script\n";
    auto lines = split_lines(metadata_toml);
    for (const auto& line : lines) {
        if (line.empty()) {
            oss << "#\n";
        } else {
            oss << "# " << line << "\n";
        }
    }
    oss << "# ///\n";
    return oss.str();
}

std::string extract_requirement_name(std::string_view req_str) {
    // Обрезаем ведущие пробелы.
    size_t start = 0;
    while (start < req_str.size() &&
           (req_str[start] == ' ' || req_str[start] == '\t' ||
            req_str[start] == '\r' || req_str[start] == '\n')) {
        ++start;
    }
    size_t end = start;
    while (end < req_str.size()) {
        char c = req_str[end];
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.') {
            ++end;
        } else {
            break;
        }
    }
    return std::string(req_str.substr(start, end - start));
}

// ============================================================================
// Pep723Metadata / Pep723Script strict parsing
// ============================================================================

namespace {

/// Разобрать TOML-строку метаданных PEP 723 в структуру Pep723Metadata.
Pep723Result<Pep723Metadata> parse_metadata_toml(std::string_view raw_toml,
                                                 std::string_view full_script) {
    Pep723Metadata meta;
    meta.raw = std::string(raw_toml);
    meta.script_content = std::string(full_script);
    meta.is_pep723 = true;

    try {
        ::toml::value root = ::toml::parse_str(std::string(raw_toml));

        // dependencies = [...]
        if (auto it = root.as_table().find("dependencies"); it != root.as_table().end()) {
            const auto& deps = it->second;
            if (!deps.is_array()) {
                return Pep723Error(
                    Pep723ErrorKind::InvalidToml,
                    "Failed to parse `dependencies`: expected an array of strings");
            }
            meta.dependencies = toml_as_string_array(deps);
        }

        // requires-python = "..."
        if (auto it = root.as_table().find("requires-python"); it != root.as_table().end()) {
            const auto& rp = it->second;
            if (!rp.is_string()) {
                return Pep723Error(
                    Pep723ErrorKind::InvalidToml,
                    "Failed to parse `requires-python`: expected a string");
            }
            meta.python_version = rp.as_string().str;
            meta.requires_python = rp.as_string().str;
        }

        // [tool.uv]
        if (auto tool_it = root.as_table().find("tool");
            tool_it != root.as_table().end()) {
            const auto& tool_val = tool_it->second;
            if (tool_val.is_table()) {
                const auto& tool_tbl = tool_val.as_table();
                if (auto uv_it = tool_tbl.find("uv"); uv_it != tool_tbl.end()) {
                    const auto& uv_val = uv_it->second;
                    std::ostringstream uv_oss;
                    if (uv_val.is_table()) {
                        const auto& uv_tbl = uv_val.as_table();
                        for (const auto& [k, v] : uv_tbl) {
                            uv_oss << k << " = " << serialize_toml_value(v) << "\n";
                        }
                        if (auto en_it = uv_tbl.find("exclude-newer"); en_it != uv_tbl.end()) {
                            auto en = toml_as_string(en_it->second);
                            if (en.has_value()) meta.exclude_newer = *en;
                        }
                        if (auto idx_it = uv_tbl.find("index"); idx_it != uv_tbl.end()) {
                            const auto& idx = idx_it->second;
                            if (idx.is_array()) {
                                for (const auto& item : idx.as_array()) {
                                    if (item.is_table()) {
                                        const auto& itbl = item.as_table();
                                        if (auto u_it = itbl.find("url"); u_it != itbl.end()) {
                                            auto u = toml_as_string(u_it->second);
                                            if (u.has_value()) meta.index_urls.push_back(*u);
                                        }
                                    } else if (item.is_string()) {
                                        meta.index_urls.push_back(item.as_string().str);
                                    }
                                }
                            }
                        }
                        if (auto src_it = uv_tbl.find("sources"); src_it != uv_tbl.end()) {
                            std::ostringstream src_oss;
                            src_oss << serialize_toml_value(src_it->second);
                            meta.sources_raw = src_oss.str();
                        }
                    }
                    meta.tool_uv_raw = uv_oss.str();
                }
            }
        }
    } catch (const ::toml::syntax_error& err) {
        return Pep723Error(
            Pep723ErrorKind::InvalidToml,
            std::string("Failed to parse PEP 723 metadata TOML: ") + err.what());
    } catch (const std::exception& err) {
        return Pep723Error(
            Pep723ErrorKind::InvalidToml,
            std::string("Failed to parse PEP 723 metadata TOML: ") + err.what());
    }

    return meta;
}

} // namespace

Pep723Result<std::optional<Pep723Metadata>> Pep723Script::parse_strict(
    std::string_view contents) {
    auto tag_res = ScriptTag::parse(contents);
    if (!tag_res.ok()) {
        return tag_res.error();
    }
    if (!tag_res.value().has_value()) {
        return std::optional<Pep723Metadata>(std::nullopt);
    }
    auto meta_res = parse_metadata_toml(tag_res.value()->metadata, contents);
    if (!meta_res.ok()) {
        return meta_res.error();
    }
    return std::optional<Pep723Metadata>(std::move(meta_res.value()));
}

} // namespace yv::scripts
