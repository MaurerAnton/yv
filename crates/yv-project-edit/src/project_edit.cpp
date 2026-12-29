// yv-project-edit/src/project_edit.cpp: высокоуровневый редактор pyproject.toml.
#include "yv/project_edit.hpp"
#include "yv/fs.hpp"
#include "yv/normalize.hpp"

#include <toml.hpp>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace yv::project_edit {

// ============================================================================
// Вспомогательные функции
// ============================================================================

std::string normalize_pkg_name(std::string_view name) {
    try {
        return yv::PackageName::normalize(name);
    } catch (...) {
        // Fallback PEP 503: нижний регистр, серии [-_.] -> один '-'.
        std::string out;
        bool prev_sep = false;
        for (unsigned char ch : name) {
            if (ch == '-' || ch == '_' || ch == '.') {
                if (!out.empty() && !prev_sep) {
                    out.push_back('-');
                    prev_sep = true;
                }
            } else {
                out.push_back(static_cast<char>(std::tolower(ch)));
                prev_sep = false;
            }
        }
        while (!out.empty() && out.back() == '-') out.pop_back();
        return out;
    }
}

std::string extract_pkg_name(std::string_view req_str) {
    size_t start = 0;
    while (start < req_str.size() &&
           (req_str[start] == ' ' || req_str[start] == '\t' ||
            req_str[start] == '\r' || req_str[start] == '\n')) {
        ++start;
    }
    size_t end = start;
    while (end < req_str.size()) {
        char c = req_str[end];
        if (std::isalnum(static_cast<unsigned char>(c)) ||
            c == '-' || c == '_' || c == '.') {
            ++end;
        } else {
            break;
        }
    }
    return std::string(req_str.substr(start, end - start));
}

std::string escape_toml_basic_string(std::string_view s) {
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

std::string format_toml_string(std::string_view s, char preferred_quote) {
    if (preferred_quote == '\'' && s.find('\'') == std::string_view::npos &&
        s.find('\n') == std::string_view::npos &&
        s.find('\r') == std::string_view::npos) {
        std::string out;
        out.reserve(s.size() + 2);
        out.push_back('\'');
        out.append(s);
        out.push_back('\'');
        return out;
    }
    return escape_toml_basic_string(s);
}

namespace {

/// Удалить первую строку в секции, объявляющую ключ (сравнение по нормализованному имени).
bool erase_key_line_in_section(TomlSpanDoc& doc,
                               std::string_view section_name,
                               std::string_view norm_key) {
    auto sec = doc.find_section(section_name);
    if (!sec.has_value()) return false;

    std::string_view text = doc.text();
    size_t pos = sec->header_end;
    while (pos < sec->body_end) {
        size_t ls = pos;
        size_t nl = text.find('\n', pos);
        size_t le = (nl == std::string_view::npos || nl + 1 > sec->body_end)
                        ? sec->body_end
                        : nl + 1;
        std::string_view line = text.substr(ls, le - ls);
        // Извлечь ключ до '='.
        size_t eq = line.find('=');
        if (eq != std::string_view::npos) {
            std::string_view key_part = line.substr(0, eq);
            // Убрать пробелы и возможные кавычки вокруг ключа.
            while (!key_part.empty() && (key_part.front() == ' ' || key_part.front() == '\t')) {
                key_part.remove_prefix(1);
            }
            while (!key_part.empty() &&
                   (key_part.back() == ' ' || key_part.back() == '\t')) {
                key_part.remove_suffix(1);
            }
            if (key_part.size() >= 2 &&
                ((key_part.front() == '"' && key_part.back() == '"') ||
                 (key_part.front() == '\'' && key_part.back() == '\''))) {
                key_part.remove_prefix(1);
                key_part.remove_suffix(1);
            }
            if (normalize_pkg_name(key_part) == norm_key) {
                size_t erase_len = le - ls;
                // Если это единственная строка секции, заодно убрать пустую строку перед заголовком.
                doc = TomlSpanDoc(std::string(text.substr(0, ls)) + std::string(text.substr(le)),
                                  doc.eol());
                (void)erase_len;
                return true;
            }
        }
        pos = le;
    }
    return false;
}

/// Проверить, что документ валиден как TOML.
void validate_toml(std::string_view raw) {
    try {
        (void)::toml::parse_str(std::string(raw));
    } catch (const ::toml::syntax_error& err) {
        throw ProjectEditError(
            ProjectEditErrorKind::Parse,
            std::string("Failed to parse `pyproject.toml`: ") + err.what());
    } catch (const std::exception& err) {
        throw ProjectEditError(
            ProjectEditErrorKind::Parse,
            std::string("Failed to parse `pyproject.toml`: ") + err.what());
    }
}

/// Общие helper-функции для работы с массивами зависимостей.
ArrayEdit add_requirement_to_array(TomlSpanDoc& doc,
                                   std::string_view section,
                                   std::string_view key,
                                   std::string_view req_str,
                                   std::string_view pkg_name,
                                   bool upgrade_existing) {
    std::string target_norm = normalize_pkg_name(
        pkg_name.empty() ? extract_pkg_name(req_str) : pkg_name);

    auto existing = doc.find_array(section, key);
    if (existing.has_value()) {
        std::vector<size_t> matches;
        for (size_t i = 0; i < existing->elements.size(); ++i) {
            std::string elem_norm = normalize_pkg_name(extract_pkg_name(existing->elements[i]));
            if (elem_norm == target_norm) {
                matches.push_back(i);
            }
        }
        if (!matches.empty()) {
            if (!upgrade_existing) {
                return ArrayEdit{ArrayEdit::Kind::Update, matches[0]};
            }
            if (matches.size() > 1) {
                ProjectEditError err(
                    ProjectEditErrorKind::Ambiguous,
                    "Cannot perform ambiguous update; found multiple entries for `" +
                        target_norm + "`",
                    target_norm);
                for (size_t idx : matches) {
                    err.requirements.push_back(existing->elements[idx]);
                }
                throw err;
            }
            ArrayEdit edit = doc.add_or_update_array_element(
                section, key, req_str, matches[0], true);
            validate_toml(doc.raw());
            return edit;
        }
    }

    ArrayEdit edit = doc.add_or_update_array_element(section, key, req_str, std::nullopt, true);
    validate_toml(doc.raw());
    return edit;
}

bool remove_requirement_from_array(TomlSpanDoc& doc,
                                   std::string_view section,
                                   std::string_view key,
                                   std::string_view pkg_name) {
    std::string target_norm = normalize_pkg_name(pkg_name);
    auto existing = doc.find_array(section, key);
    if (!existing.has_value()) return false;

    std::vector<size_t> matches;
    for (size_t i = 0; i < existing->elements.size(); ++i) {
        std::string elem_norm = normalize_pkg_name(extract_pkg_name(existing->elements[i]));
        if (elem_norm == target_norm) {
            matches.push_back(i);
        }
    }
    if (matches.empty()) return false;
    if (matches.size() > 1) {
        ProjectEditError err(
            ProjectEditErrorKind::Ambiguous,
            "Cannot perform ambiguous removal; found multiple entries for `" +
                target_norm + "`",
            target_norm);
        for (size_t idx : matches) {
            err.requirements.push_back(existing->elements[idx]);
        }
        throw err;
    }

    bool removed = doc.remove_array_element_at(section, key, matches[0]);
    if (removed) validate_toml(doc.raw());
    return removed;
}

} // namespace

// ============================================================================
// PyProjectTomlMut
// ============================================================================

PyProjectTomlMut::PyProjectTomlMut(std::string raw, DependencyTarget target)
    : doc_(std::move(raw)), target_(target) {}

PyProjectTomlMut PyProjectTomlMut::from_toml(std::string_view raw, DependencyTarget target) {
    validate_toml(raw);
    return PyProjectTomlMut(std::string(raw), target);
}

ArrayEdit PyProjectTomlMut::add_dependency(std::string_view req_str,
                                           std::string_view pkg_name,
                                           bool upgrade_existing) {
    return add_requirement_to_array(
        doc_, project_section(), "dependencies", req_str, pkg_name, upgrade_existing);
}

bool PyProjectTomlMut::remove_dependency(std::string_view pkg_name) {
    return remove_requirement_from_array(doc_, project_section(), "dependencies", pkg_name);
}

ArrayEdit PyProjectTomlMut::add_optional_dependency(std::string_view extra,
                                                    std::string_view req_str,
                                                    std::string_view pkg_name,
                                                    bool upgrade_existing) {
    std::string extra_norm = normalize_pkg_name(extra);
    std::string section = target_ == DependencyTarget::Script
                              ? std::string("project.optional-dependencies")
                              : std::string("project.optional-dependencies");
    return add_requirement_to_array(
        doc_, section, extra_norm, req_str, pkg_name, upgrade_existing);
}

bool PyProjectTomlMut::remove_optional_dependency(std::string_view extra,
                                                  std::string_view pkg_name) {
    std::string extra_norm = normalize_pkg_name(extra);
    return remove_requirement_from_array(
        doc_, "project.optional-dependencies", extra_norm, pkg_name);
}

ArrayEdit PyProjectTomlMut::add_dependency_group_requirement(std::string_view group,
                                                             std::string_view req_str,
                                                             std::string_view pkg_name,
                                                             bool upgrade_existing) {
    std::string group_norm = normalize_pkg_name(group);
    return add_requirement_to_array(
        doc_, "dependency-groups", group_norm, req_str, pkg_name, upgrade_existing);
}

bool PyProjectTomlMut::remove_dependency_group_requirement(std::string_view group,
                                                           std::string_view pkg_name) {
    std::string group_norm = normalize_pkg_name(group);
    return remove_requirement_from_array(doc_, "dependency-groups", group_norm, pkg_name);
}

ArrayEdit PyProjectTomlMut::add_dev_dependency(std::string_view req_str,
                                               std::string_view pkg_name,
                                               bool upgrade_existing) {
    return add_dependency_group_requirement("dev", req_str, pkg_name, upgrade_existing);
}

bool PyProjectTomlMut::remove_dev_dependency(std::string_view pkg_name) {
    return remove_dependency_group_requirement("dev", pkg_name);
}

void PyProjectTomlMut::add_source(std::string_view pkg_name, std::string_view source_toml) {
    std::string norm = normalize_pkg_name(pkg_name);
    doc_.set_raw_value("tool.uv.sources", norm, source_toml);
    validate_toml(doc_.raw());
}

bool PyProjectTomlMut::remove_source(std::string_view pkg_name) {
    std::string norm = normalize_pkg_name(pkg_name);
    bool removed = erase_key_line_in_section(doc_, "tool.uv.sources", norm);
    if (removed) validate_toml(doc_.raw());
    return removed;
}

void PyProjectTomlMut::set_version(std::string_view new_version) {
    doc_.set_string_value(project_section(), "version", new_version);
    validate_toml(doc_.raw());
}

void PyProjectTomlMut::set_requires_python(std::string_view spec) {
    doc_.set_string_value(project_section(), "requires-python", spec);
    validate_toml(doc_.raw());
}

void PyProjectTomlMut::add_workspace_member(std::string_view member_glob) {
    auto existing = doc_.find_array("tool.uv.workspace", "members");
    if (existing.has_value()) {
        for (const auto& m : existing->elements) {
            if (m == member_glob) return;
        }
    }
    doc_.add_or_update_array_element(
        "tool.uv.workspace", "members", member_glob, std::nullopt, true);
    validate_toml(doc_.raw());
}

void PyProjectTomlMut::write_atomic(const std::filesystem::path& path) const {
    try {
        yv::fs_util::write_atomic(path, doc_.raw());
    } catch (const std::exception& err) {
        throw ProjectEditError(
            ProjectEditErrorKind::Io,
            std::string("Failed to write `") + path.string() + "`: " + err.what());
    }
}

} // namespace yv::project_edit
