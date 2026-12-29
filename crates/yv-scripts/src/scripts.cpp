// yv-scripts/src/scripts.cpp: операции редактирования и записи PEP 723 скриптов.
#include "yv/scripts.hpp"
#include "yv/fs.hpp"
#include "yv/normalize.hpp"

#include <toml.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace yv::scripts {

namespace {

/// Разбить текст на строки с сохранением информации о переносах.
std::vector<std::string> split_keep_lines(std::string_view text) {
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) {
            lines.emplace_back(text.substr(pos));
            break;
        }
        lines.emplace_back(text.substr(pos, nl - pos + 1));
        pos = nl + 1;
    }
    return lines;
}

/// Извлечь шебанг из начала содержимого скрипта. Возвращает (shebang, остаток).
std::pair<std::string, std::string> extract_shebang(std::string_view contents) {
    if (contents.size() >= 2 && contents.substr(0, 2) == "#!") {
        size_t nl = contents.find('\n');
        if (nl == std::string_view::npos) {
            std::string sb(contents);
            if (!sb.empty() && sb.back() == '\r') sb.pop_back();
            return {sb, ""};
        }
        std::string sb(contents.substr(0, nl));
        if (!sb.empty() && sb.back() == '\r') sb.pop_back();
        return {sb, std::string(contents.substr(nl + 1))};
    }
    return {"", std::string(contents)};
}

/// Экранировать строку для помещения в TOML basic string.
std::string escape_toml_string(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (char c : s) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '"':  out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:   out.push_back(c); break;
        }
    }
    out.push_back('"');
    return out;
}

/// Найти границы значения массива `key = [...]` в сыром TOML-тексте.
/// Возвращает пару (позиция открывающей '[', позиция закрывающей ']').
std::optional<std::pair<size_t, size_t>> find_toml_array_bounds(
    std::string_view raw, std::string_view key) {
    // Ищем объявление ключа в начале строки (без учёта ведущих пробелов).
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t line_start = pos;
        size_t line_end = raw.find('\n', pos);
        if (line_end == std::string_view::npos) line_end = raw.size();

        size_t trim = line_start;
        while (trim < line_end && (raw[trim] == ' ' || raw[trim] == '\t')) ++trim;

        if (raw.substr(trim, key.size()) == key) {
            size_t after = trim + key.size();
            while (after < line_end && (raw[after] == ' ' || raw[after] == '\t')) ++after;
            if (after < line_end && raw[after] == '=') {
                size_t open = raw.find('[', after + 1);
                if (open != std::string_view::npos) {
                    // Найти закрывающую скобку с учётом строк и комментариев.
                    size_t i = open + 1;
                    bool in_str = false;
                    char quote_ch = 0;
                    while (i < raw.size()) {
                        char c = raw[i];
                        if (in_str) {
                            if (c == '\\' && i + 1 < raw.size()) {
                                i += 2;
                                continue;
                            }
                            if (c == quote_ch) in_str = false;
                        } else {
                            if (c == '"' || c == '\'') {
                                in_str = true;
                                quote_ch = c;
                            } else if (c == '#') {
                                size_t nl = raw.find('\n', i);
                                if (nl == std::string_view::npos) break;
                                i = nl;
                                continue;
                            } else if (c == ']') {
                                return std::make_pair(open, i);
                            }
                        }
                        ++i;
                    }
                }
            }
        }
        if (line_end == raw.size()) break;
        pos = line_end + 1;
    }
    return std::nullopt;
}

/// Извлечь строковые элементы массива TOML в диапазоне [open+1, close).
std::vector<std::string> parse_array_strings(std::string_view raw, size_t open, size_t close) {
    std::vector<std::string> items;
    size_t i = open + 1;
    while (i < close) {
        // Пропускаем пробелы, переводы строк и комментарии.
        while (i < close && (raw[i] == ' ' || raw[i] == '\t' || raw[i] == '\r' || raw[i] == '\n')) {
            ++i;
        }
        if (i >= close) break;
        if (raw[i] == '#') {
            while (i < close && raw[i] != '\n') ++i;
            continue;
        }
        if (raw[i] == ',') {
            ++i;
            continue;
        }
        if (raw[i] == '"' || raw[i] == '\'') {
            char q = raw[i++];
            std::string val;
            while (i < close && raw[i] != q) {
                if (q == '"' && raw[i] == '\\' && i + 1 < close) {
                    ++i;
                    switch (raw[i]) {
                    case 'n': val.push_back('\n'); break;
                    case 'r': val.push_back('\r'); break;
                    case 't': val.push_back('\t'); break;
                    case '"': val.push_back('"'); break;
                    case '\\': val.push_back('\\'); break;
                    default: val.push_back(raw[i]); break;
                    }
                } else {
                    val.push_back(raw[i]);
                }
                ++i;
            }
            if (i < close && raw[i] == q) ++i;
            items.push_back(std::move(val));
        } else {
            // Пропустить нестроковый токен.
            while (i < close && raw[i] != ',' && raw[i] != '\n') ++i;
        }
    }
    return items;
}

/// Сформировать TOML-текст массива `dependencies = ...` с сохранением стиля.
std::string format_dependencies_array(const std::vector<std::string>& deps,
                                      bool multiline) {
    if (deps.empty()) {
        return "dependencies = []\n";
    }
    if (multiline) {
        std::ostringstream oss;
        oss << "dependencies = [\n";
        for (const auto& d : deps) {
            oss << "  " << escape_toml_string(d) << ",\n";
        }
        oss << "]\n";
        return oss.str();
    }
    std::ostringstream oss;
    oss << "dependencies = [";
    for (size_t i = 0; i < deps.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << escape_toml_string(deps[i]);
    }
    oss << "]\n";
    return oss.str();
}

/// Заменить или добавить массив `dependencies` в raw TOML, сохраняя остальной текст.
std::string replace_dependencies_in_raw(std::string_view raw,
                                        const std::vector<std::string>& deps,
                                        bool had_array) {
    auto bounds = find_toml_array_bounds(raw, "dependencies");
    if (bounds.has_value()) {
        auto [open, close] = *bounds;
        // Найти начало объявления ключа в строке.
        size_t decl_start = raw.rfind('\n', open);
        decl_start = (decl_start == std::string_view::npos) ? 0 : decl_start + 1;
        size_t after_close = close + 1;
        if (after_close < raw.size() && raw[after_close] == '\n') ++after_close;

        std::string formatted = format_dependencies_array(deps, had_array);
        std::string out;
        out.append(raw.substr(0, decl_start));
        out.append(formatted);
        out.append(raw.substr(after_close));
        return out;
    }
    std::string out(raw);
    if (!out.empty() && out.back() != '\n') out.push_back('\n');
    out.append(format_dependencies_array(deps, true));
    return out;
}

/// Заменить или добавить `requires-python = "..."` в raw TOML.
std::string replace_requires_python_in_raw(std::string_view raw, std::string_view spec) {
    std::string escaped = escape_toml_string(spec);
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t line_end = raw.find('\n', pos);
        if (line_end == std::string_view::npos) line_end = raw.size();
        std::string_view line = raw.substr(pos, line_end - pos);
        size_t trim = 0;
        while (trim < line.size() && (line[trim] == ' ' || line[trim] == '\t')) ++trim;
        if (line.substr(trim, 15) == "requires-python") {
            size_t after = trim + 15;
            while (after < line.size() && (line[after] == ' ' || line[after] == '\t')) ++after;
            if (after < line.size() && line[after] == '=') {
                std::string out;
                out.append(raw.substr(0, pos));
                out.append("requires-python = ");
                out.append(escaped);
                if (line_end < raw.size()) out.push_back('\n');
                out.append(raw.substr(line_end < raw.size() ? line_end + 1 : line_end));
                return out;
            }
        }
        if (line_end == raw.size()) break;
        pos = line_end + 1;
    }
    std::string out(raw);
    if (!out.empty() && out.back() != '\n') out.push_back('\n');
    out.append("requires-python = ");
    out.append(escaped);
    out.push_back('\n');
    return out;
}

} // namespace

// ============================================================================
// Pep723Script
// ============================================================================

Pep723Script::Pep723Script(std::filesystem::path p,
                           Pep723Metadata meta,
                           std::string pre,
                           std::string post)
    : path(std::move(p)),
      metadata(std::move(meta)),
      prelude(std::move(pre)),
      postlude(std::move(post)) {}

std::optional<Pep723Metadata> Pep723Script::parse(const std::string& content) {
    auto res = parse_strict(content);
    if (!res.ok()) return std::nullopt;
    return res.value();
}

std::optional<Pep723Metadata> Pep723Script::parse_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return std::nullopt;
    std::string content((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    return parse(content);
}

bool Pep723Script::is_pep723(const std::string& content) {
    auto tag = ScriptTag::parse(content);
    if (!tag.ok() || !tag.value().has_value()) return false;
    // Проверяем, что блок является именно валидным TOML-блоком PEP 723.
    auto res = parse_strict(content);
    return res.ok() && res.value().has_value();
}

Pep723Result<std::optional<Pep723Script>> Pep723Script::from_contents(
    const std::filesystem::path& path,
    std::string_view contents) {
    auto tag_res = ScriptTag::parse(contents);
    if (!tag_res.ok()) {
        return tag_res.error();
    }
    if (!tag_res.value().has_value()) {
        return std::optional<Pep723Script>(std::nullopt);
    }
    auto& tag = *tag_res.value();
    auto meta_res = parse_strict(contents);
    if (!meta_res.ok()) {
        return meta_res.error();
    }
    if (!meta_res.value().has_value()) {
        return std::optional<Pep723Script>(std::nullopt);
    }
    std::error_code ec;
    std::filesystem::path abs_path = std::filesystem::absolute(path, ec);
    if (ec) abs_path = path;
    Pep723Script script(std::move(abs_path),
                        std::move(*meta_res.value()),
                        std::move(tag.prelude),
                        std::move(tag.postlude));
    return std::optional<Pep723Script>(std::move(script));
}

Pep723Result<std::optional<Pep723Script>> Pep723Script::from_path(
    const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return Pep723Error(
            Pep723ErrorKind::IoError,
            "Failed to read script file `" + path.string() + "`");
    }
    std::string contents((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
    return from_contents(path, contents);
}

Pep723Result<void> Pep723Script::create(
    const std::filesystem::path& path,
    std::string_view requires_python,
    std::optional<std::string_view> existing_contents,
    bool bare) {
    std::string script_name = path.filename().string();
    if (script_name.empty()) {
        return Pep723Error(
            Pep723ErrorKind::InvalidFilename,
            "Invalid filename `" + path.string() + "` supplied");
    }

    // Формируем TOML метаданных по умолчанию.
    std::ostringstream meta_oss;
    if (!requires_python.empty()) {
        meta_oss << "requires-python = \"" << requires_python << "\"\n";
    }
    meta_oss << "dependencies = []\n";
    std::string metadata_block = serialize_metadata(meta_oss.str());

    std::string script;
    if (existing_contents.has_value()) {
        auto [shebang, body] = extract_shebang(*existing_contents);
        std::string pre;
        if (!shebang.empty()) {
            pre += shebang;
            pre += "\n#\n";
        }
        script = pre + metadata_block + body;
    } else if (bare) {
        script = metadata_block;
    } else {
        // Имя функции/шаблона без расширения .py.
        std::string stem = path.stem().string();
        if (stem.empty()) stem = script_name;
        script = metadata_block +
                 "\ndef main() -> None:\n"
                 "    print(\"Hello from " + stem + "!\")\n"
                 "\n\nif __name__ == \"__main__\":\n"
                 "    main()\n";
    }

    try {
        yv::fs_util::write_atomic(path, script);
    } catch (const std::exception& err) {
        return Pep723Error(
            Pep723ErrorKind::IoError,
            std::string("Failed to write script `") + path.string() + "`: " + err.what());
    }
    return Pep723Result<void>();
}

std::string Pep723Script::to_string(std::string_view metadata_toml) const {
    return prelude + serialize_metadata(metadata_toml) + postlude;
}

std::string Pep723Script::to_string() const {
    return to_string(metadata.raw);
}

Pep723Result<void> Pep723Script::write(std::string_view metadata_toml) const {
    std::string content = to_string(metadata_toml);
    try {
        yv::fs_util::write_atomic(path, content);
    } catch (const std::exception& err) {
        return Pep723Error(
            Pep723ErrorKind::IoError,
            std::string("Failed to write script `") + path.string() + "`: " + err.what());
    }
    return Pep723Result<void>();
}

Pep723Result<void> Pep723Script::write() const {
    return write(metadata.raw);
}

Pep723Result<void> Pep723Script::add_dependency(std::string_view req_str) {
    auto bounds = find_toml_array_bounds(metadata.raw, "dependencies");
    bool had_multiline = false;
    std::vector<std::string> deps;
    if (bounds.has_value()) {
        auto [open, close] = *bounds;
        had_multiline = metadata.raw.substr(open, close - open).find('\n') != std::string::npos;
        deps = parse_array_strings(metadata.raw, open, close);
    } else {
        had_multiline = true;
    }

    // Не добавляем точный дубликат строки зависимости.
    for (const auto& d : deps) {
        if (d == req_str) {
            return Pep723Result<void>();
        }
    }
    deps.emplace_back(req_str);

    std::string updated = replace_dependencies_in_raw(metadata.raw, deps, had_multiline);
    // Валидируем новый TOML перед записью.
    try {
        (void)::toml::parse_str(updated);
    } catch (const std::exception& err) {
        return Pep723Error(
            Pep723ErrorKind::InvalidToml,
            std::string("Edited PEP 723 metadata is invalid TOML: ") + err.what());
    }

    metadata.raw = updated;
    metadata.dependencies = deps;
    auto wres = write(updated);
    if (!wres.ok()) return wres;
    return Pep723Result<void>();
}

Pep723Result<bool> Pep723Script::remove_dependency(std::string_view pkg_name) {
    std::string normalized_target;
    try {
        normalized_target = yv::PackageName::normalize(pkg_name);
    } catch (...) {
        normalized_target = std::string(pkg_name);
        std::transform(normalized_target.begin(), normalized_target.end(),
                       normalized_target.begin(),
                       [](unsigned char c) {
                           return (c == '_' || c == '.') ? '-' : std::tolower(c);
                       });
    }

    auto bounds = find_toml_array_bounds(metadata.raw, "dependencies");
    if (!bounds.has_value()) {
        return false;
    }
    auto [open, close] = *bounds;
    bool had_multiline = metadata.raw.substr(open, close - open).find('\n') != std::string::npos;
    auto deps = parse_array_strings(metadata.raw, open, close);

    std::vector<std::string> remaining;
    bool removed = false;
    for (const auto& d : deps) {
        std::string name = extract_requirement_name(d);
        std::string norm_name = name;
        try {
            norm_name = yv::PackageName::normalize(name);
        } catch (...) {
            std::transform(norm_name.begin(), norm_name.end(), norm_name.begin(),
                           [](unsigned char c) {
                               return (c == '_' || c == '.') ? '-' : std::tolower(c);
                           });
        }
        if (norm_name == normalized_target) {
            removed = true;
        } else {
            remaining.push_back(d);
        }
    }

    if (!removed) {
        return false;
    }

    std::string updated = replace_dependencies_in_raw(metadata.raw, remaining, had_multiline);
    try {
        (void)::toml::parse_str(updated);
    } catch (const std::exception& err) {
        return Pep723Error(
            Pep723ErrorKind::InvalidToml,
            std::string("Edited PEP 723 metadata is invalid TOML: ") + err.what());
    }

    metadata.raw = updated;
    metadata.dependencies = remaining;
    auto wres = write(updated);
    if (!wres.ok()) return wres.error();
    return true;
}

Pep723Result<void> Pep723Script::set_requires_python(std::string_view spec) {
    std::string updated = replace_requires_python_in_raw(metadata.raw, spec);
    try {
        (void)::toml::parse_str(updated);
    } catch (const std::exception& err) {
        return Pep723Error(
            Pep723ErrorKind::InvalidToml,
            std::string("Edited PEP 723 metadata is invalid TOML: ") + err.what());
    }

    metadata.raw = updated;
    metadata.python_version = std::string(spec);
    metadata.requires_python = std::string(spec);
    auto wres = write(updated);
    if (!wres.ok()) return wres;
    return Pep723Result<void>();
}

Pep723Result<void> Pep723Script::update_metadata(
    const std::function<void(std::string& raw_toml)>& mutator) {
    std::string updated = metadata.raw;
    if (mutator) {
        mutator(updated);
    }
    Pep723Metadata parsed;
    try {
        auto tag_res = ScriptTag::parse(serialize_metadata(updated));
        if (!tag_res.ok()) return tag_res.error();
        ::toml::value root = ::toml::parse_str(updated);
        parsed = metadata;
        parsed.raw = updated;
        parsed.dependencies.clear();
        if (auto it = root.as_table().find("dependencies");
            it != root.as_table().end() && it->second.is_array()) {
            for (const auto& v : it->second.as_array()) {
                if (v.is_string()) parsed.dependencies.push_back(v.as_string().str);
            }
        }
        if (auto it = root.as_table().find("requires-python");
            it != root.as_table().end() && it->second.is_string()) {
            parsed.python_version = it->second.as_string().str;
            parsed.requires_python = it->second.as_string().str;
        }
    } catch (const std::exception& err) {
        return Pep723Error(
            Pep723ErrorKind::InvalidToml,
            std::string("Updated PEP 723 metadata is invalid TOML: ") + err.what());
    }
    metadata = std::move(parsed);
    return write(metadata.raw);
}

Pep723Result<void> Pep723Script::update_metadata_struct(
    const std::function<void(Pep723Metadata&)>& mutator) {
    Pep723Metadata updated = metadata;
    if (mutator) {
        mutator(updated);
    }
    // Собираем обновлённый TOML из структуры через update_metadata-подобную валидацию.
    std::ostringstream oss;
    if (updated.requires_python.has_value() && !updated.requires_python->empty()) {
        oss << "requires-python = " << escape_toml_string(*updated.requires_python) << "\n";
    } else if (!updated.python_version.empty()) {
        oss << "requires-python = " << escape_toml_string(updated.python_version) << "\n";
    }
    oss << format_dependencies_array(updated.dependencies, true);
    if (!updated.tool_uv_raw.empty()) {
        oss << "\n[tool.uv]\n" << updated.tool_uv_raw;
        if (updated.tool_uv_raw.back() != '\n') oss << "\n";
    }
    std::string raw_toml = oss.str();
    try {
        (void)::toml::parse_str(raw_toml);
    } catch (const std::exception& err) {
        return Pep723Error(
            Pep723ErrorKind::InvalidToml,
            std::string("Updated PEP 723 metadata is invalid TOML: ") + err.what());
    }
    updated.raw = raw_toml;
    metadata = std::move(updated);
    return write(metadata.raw);
}

bool Pep723Script::has_empty_metadata() const noexcept {
    return metadata.dependencies.empty() &&
           metadata.python_version.empty() &&
           metadata.tool_uv_raw.empty();
}

} // namespace yv::scripts
