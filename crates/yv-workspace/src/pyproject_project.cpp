// yv-workspace: разбор метаданных PEP 621 (ProjectName, License, ProjectMetadata)
#include "yv/workspace/pyproject.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace yv::workspace {

namespace {

// Прочитать строковый массив из таблицы toml11.
std::vector<std::string> get_string_array(const ::toml::table& tbl, std::string_view key,
                                          const std::string& file_path) {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return {};
    if (!it->second.is_array()) {
        throw PyprojectTomlError(PyprojectTomlError::Kind::Toml,
                                 "Expected array of strings for `" + std::string(key) + "`",
                                 file_path);
    }
    std::vector<std::string> out;
    for (const auto& elem : it->second.as_array()) {
        if (!elem.is_string()) {
            throw PyprojectTomlError(PyprojectTomlError::Kind::Toml,
                                     "Expected string element in `" + std::string(key) + "`",
                                     file_path);
        }
        out.push_back(elem.as_string().str);
    }
    return out;
}

// Прочитать таблицу строковых пар (urls, scripts, gui-scripts).
std::map<std::string, std::string> get_string_map(const ::toml::table& tbl, std::string_view key,
                                                  const std::string& file_path) {
    std::map<std::string, std::string> out;
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return out;
    if (!it->second.is_table()) {
        throw PyprojectTomlError(PyprojectTomlError::Kind::Toml,
                                 "Expected table for `" + std::string(key) + "`",
                                 file_path);
    }
    for (const auto& [k, v] : it->second.as_table()) {
        if (v.is_string()) {
            out.emplace(std::string(k.str()), v.as_string().str);
        }
    }
    return out;
}

// Разобрать список авторов/сопровождающих PEP 621 ({name, email}).
std::vector<Person> parse_persons(const ::toml::table& tbl, std::string_view key,
                                  const std::string& file_path) {
    std::vector<Person> out;
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return out;
    if (!it->second.is_array()) {
        throw PyprojectTomlError(PyprojectTomlError::Kind::Toml,
                                 "Expected array of tables for `" + std::string(key) + "`",
                                 file_path);
    }
    for (const auto& elem : it->second.as_array()) {
        if (!elem.is_table()) continue;
        const auto& pt = elem.as_table();
        Person p;
        if (auto n = pt.find("name"); n != pt.end() && n->second.is_string()) {
            p.name = n->second.as_string().str;
        }
        if (auto e = pt.find("email"); e != pt.end() && e->second.is_string()) {
            p.email = e->second.as_string().str;
        }
        out.push_back(std::move(p));
    }
    return out;
}

} // namespace


ProjectName ProjectName::parse(std::string_view raw) {
    if (raw.empty() || !PackageName::is_valid(raw)) {
        throw PyprojectTomlError(PyprojectTomlError::Kind::InvalidProjectName,
                                 "Invalid project name: `" + std::string(raw) + "`");
    }
    std::string norm = PackageName::normalize(raw);
    return ProjectName(std::string(raw), std::move(norm));
}

std::optional<ProjectName> ProjectName::try_parse(std::string_view raw) noexcept {
    try {
        if (raw.empty() || !PackageName::is_valid(raw)) return std::nullopt;
        std::string norm = PackageName::normalize(raw);
        return ProjectName(std::string(raw), std::move(norm));
    } catch (...) {
        return std::nullopt;
    }
}

bool ProjectName::is_reserved() const {
    return is_reserved_package_name(normalized_);
}

bool ProjectName::is_valid_project_name() const {
    return !raw_.empty() && PackageName::is_valid(raw_);
}

// ============================================================================
// License::is_valid_spdx
// ============================================================================

bool License::is_valid_spdx(std::string_view expr) {
    // Упрощённая синтаксическая валидация SPDX-выражения:
    // непустая строка, допустимые символы идентификаторов/операторов, баланс скобок.
    std::string_view trimmed = expr;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) {
        trimmed.remove_prefix(1);
    }
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) {
        trimmed.remove_suffix(1);
    }
    if (trimmed.empty()) return false;
    int depth = 0;
    for (char c : trimmed) {
        if (c == '(') {
            ++depth;
        } else if (c == ')') {
            if (--depth < 0) return false;
        } else if (!std::isalnum(static_cast<unsigned char>(c)) &&
                   c != '-' && c != '.' && c != '+' && c != ' ' &&
                   c != ':' && c != '/') {
            return false;
        }
    }
    return depth == 0;
}

// ============================================================================
// ProjectMetadata
// ============================================================================

bool ProjectMetadata::is_dynamic(std::string_view field) const {
    return std::find(dynamic.begin(), dynamic.end(), field) != dynamic.end();
}

std::optional<VersionSpecifiers> ProjectMetadata::parsed_requires_python() const {
    if (!requires_python.has_value() || requires_python->empty()) {
        return std::nullopt;
    }
    try {
        return VersionSpecifiers::parse(*requires_python);
    } catch (...) {
        return std::nullopt;
    }
}

ProjectMetadata ProjectMetadata::from_toml_table(const ::toml::value& table,
                                                 const std::string& file_path) {
    if (!table.is_table()) {
        throw PyprojectTomlError(PyprojectTomlError::Kind::Toml,
                                 "Expected `[project]` to be a table", file_path);
    }
    const auto& tbl = table.as_table();
    ProjectMetadata meta;

    // name (обязательное поле в [project])
    auto name_it = tbl.find("name");
    if (name_it == tbl.end() || !name_it->second.is_string() ||
        name_it->second.as_string().str.empty()) {
        throw PyprojectTomlError(
            PyprojectTomlError::Kind::MissingName,
            "`pyproject.toml` is using the `[project]` table, but the required `project.name` "
            "field is not set",
            file_path);
    }
    meta.name = ProjectName::parse(name_it->second.as_string().str);

    // dynamic
    meta.dynamic = get_string_array(tbl, "dynamic", file_path);

    // version (обязательное, если не указано в dynamic)
    if (auto it = tbl.find("version"); it != tbl.end()) {
        if (!it->second.is_string()) {
            throw PyprojectTomlError(PyprojectTomlError::Kind::Toml,
                                     "Expected string for `project.version`", file_path);
        }
        meta.version = it->second.as_string().str;
    } else if (!meta.is_dynamic("version")) {
        throw PyprojectTomlError(
            PyprojectTomlError::Kind::MissingVersion,
            "`pyproject.toml` is using the `[project]` table, but the required "
            "`project.version` field is neither set nor present in the `project.dynamic` list",
            file_path);
    }

    if (auto it = tbl.find("description"); it != tbl.end() && it->second.is_string()) {
        meta.description = it->second.as_string().str;
    }
    if (auto it = tbl.find("requires-python"); it != tbl.end() && it->second.is_string()) {
        meta.requires_python = it->second.as_string().str;
    }

    // readme (строка или таблица {file, text, content-type, charset})
    if (auto it = tbl.find("readme"); it != tbl.end()) {
        if (it->second.is_string()) {
            Readme r;
            r.path = it->second.as_string().str;
            meta.readme = std::move(r);
        } else if (it->second.is_table()) {
            const auto& rt = it->second.as_table();
            Readme r;
            if (auto f = rt.find("file"); f != rt.end() && f->second.is_string()) {
                r.path = f->second.as_string().str;
            }
            if (auto ct = rt.find("content-type"); ct != rt.end() && ct->second.is_string()) {
                r.content_type = ct->second.as_string().str;
            }
            if (auto cs = rt.find("charset"); cs != rt.end() && cs->second.is_string()) {
                r.charset = cs->second.as_string().str;
            }
            meta.readme = std::move(r);
        }
    }

    // license (PEP 621: строка, {text = "..."} или {file = "..."}, PEP 639: SPDX-строка)
    if (auto it = tbl.find("license"); it != tbl.end()) {
        if (it->second.is_string()) {
            License lic;
            lic.kind = License::Kind::Spdx;
            lic.value = it->second.as_string().str;
            meta.license = std::move(lic);
        } else if (it->second.is_table()) {
            const auto& lt = it->second.as_table();
            License lic;
            if (auto f = lt.find("file"); f != lt.end() && f->second.is_string()) {
                lic.kind = License::Kind::File;
                lic.value = f->second.as_string().str;
                meta.license = std::move(lic);
            } else if (auto tx = lt.find("text"); tx != lt.end() && tx->second.is_string()) {
                lic.kind = License::Kind::Text;
                lic.value = tx->second.as_string().str;
                meta.license = std::move(lic);
            }
        }
    }

    meta.authors = parse_persons(tbl, "authors", file_path);
    meta.maintainers = parse_persons(tbl, "maintainers", file_path);
    meta.keywords = get_string_array(tbl, "keywords", file_path);
    meta.classifiers = get_string_array(tbl, "classifiers", file_path);
    meta.urls = get_string_map(tbl, "urls", file_path);
    meta.scripts = get_string_map(tbl, "scripts", file_path);
    meta.gui_scripts = get_string_map(tbl, "gui-scripts", file_path);
    meta.dependencies = get_string_array(tbl, "dependencies", file_path);

    // entry-points: {group = {name = value}}
    if (auto it = tbl.find("entry-points"); it != tbl.end() && it->second.is_table()) {
        for (const auto& [grp, val] : it->second.as_table()) {
            if (!val.is_table()) continue;
            for (const auto& [ep_name, ep_val] : val.as_table()) {
                if (ep_val.is_string()) {
                    meta.entry_points.emplace(
                        std::make_pair(std::string(grp.str()), std::string(ep_name.str())),
                        ep_val.as_string().str);
                }
            }
        }
    }

    // optional-dependencies: {extra = ["pkg1", "pkg2"]}
    if (auto it = tbl.find("optional-dependencies"); it != tbl.end() && it->second.is_table()) {
        for (const auto& [extra_raw, vals] : it->second.as_table()) {
            if (!vals.is_array()) continue;
            ExtraName extra = ExtraName::parse(extra_raw.str());
            std::vector<std::string> reqs;
            for (const auto& elem : vals.as_array()) {
                if (elem.is_string()) reqs.push_back(elem.as_string().str);
            }
            auto found = meta.optional_dependencies.find(extra);
            if (found != meta.optional_dependencies.end()) {
                throw PyprojectTomlError(
                    PyprojectTomlError::Kind::Toml,
                    "Duplicate normalized extra name `" + extra.as_str() + "` in "
                    "`project.optional-dependencies`",
                    file_path);
            }
            meta.optional_dependencies.emplace(std::move(extra), std::move(reqs));
        }
    }

    return meta;
}

// ============================================================================
// PyProjectToml
// ============================================================================
} // namespace yv::workspace
