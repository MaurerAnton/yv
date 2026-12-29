// yv-workspace: разбор [tool.uv] / [tool.yv] и индексов
#include "yv/workspace/sources.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace yv::workspace {

namespace {

// Проверить, является ли строка допустимым HTTP(S)/file URL.
bool has_supported_scheme(std::string_view raw) {
    auto colon = raw.find(':');
    if (colon == std::string_view::npos || colon == 0) return false;
    std::string scheme;
    scheme.reserve(colon);
    for (std::size_t i = 0; i < colon; ++i) {
        scheme.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(raw[i]))));
    }
    return scheme == "http" || scheme == "https" || scheme == "file";
}

// Прочитать массив строк из toml11-значения.
std::vector<std::string> read_string_array(const ::toml::value& v, std::string_view key) {
    if (!v.is_array()) {
        throw std::runtime_error("Expected array of strings for key `" + std::string(key) + "`");
    }
    std::vector<std::string> out;
    for (const auto& elem : v.as_array()) {
        if (!elem.is_string()) {
            throw std::runtime_error("Expected string element in `" + std::string(key) + "`");
        }
        out.push_back(elem.as_string().str);
    }
    return out;
}

// Прочитать массив PEP 508-требований из toml11-значения.
std::vector<Requirement> read_requirements(const ::toml::value& v, std::string_view key) {
    auto raw_list = read_string_array(v, key);
    std::vector<Requirement> out;
    out.reserve(raw_list.size());
    for (const auto& s : raw_list) {
        out.push_back(Requirement::parse(s));
    }
    return out;
}

// Разобрать один элемент [tool.uv.index] (таблица или строка URL).
Index parse_index_entry(const ::toml::value& val) {
    Index idx;
    if (val.is_string()) {
        idx.url = val.as_string().str;
        if (!has_supported_scheme(idx.url)) {
            throw std::runtime_error("Invalid index URL: `" + idx.url + "`");
        }
        return idx;
    }
    if (!val.is_table()) {
        throw std::runtime_error("Expected table or URL string in `tool.uv.index`");
    }
    const auto& tbl = val.as_table();
    if (auto it = tbl.find("url"); it != tbl.end() && it->second.is_string()) {
        idx.url = it->second.as_string().str;
        if (!has_supported_scheme(idx.url)) {
            throw std::runtime_error("Invalid index URL: `" + idx.url + "`");
        }
    } else if (auto nit = tbl.find("name"); nit != tbl.end() && nit->second.is_string() &&
               nit->second.as_string().str == "pypi") {
        idx.url = "https://pypi.org/simple";
    } else {
        throw std::runtime_error("Expected `url` in `tool.uv.index` table");
    }
    if (auto it = tbl.find("name"); it != tbl.end() && it->second.is_string()) {
        idx.name = it->second.as_string().str;
    }
    if (auto it = tbl.find("default"); it != tbl.end() && it->second.is_boolean()) {
        idx.default_index = it->second.as_boolean();
    }
    if (auto it = tbl.find("explicit"); it != tbl.end() && it->second.is_boolean()) {
        idx.explicit_index = it->second.as_boolean();
    }
    if (auto it = tbl.find("format"); it != tbl.end() && it->second.is_string()) {
        idx.format = it->second.as_string().str;
    }
    if (auto it = tbl.find("publish-url"); it != tbl.end() && it->second.is_string()) {
        idx.publish_url = it->second.as_string().str;
    }
    return idx;
}

// Разобрать список целей для `no-binary` / `no-build`.
std::vector<std::string> parse_disallowed_targets(const ::toml::value& v) {
    if (v.is_string()) {
        return {v.as_string().str};
    }
    return read_string_array(v, "no-binary/no-build");
}

} // namespace

std::optional<std::string> validate_http_url(std::string_view raw) {
    if (!has_supported_scheme(raw)) {
        return "Invalid URL `" + std::string(raw) + "`: expected `http://`, `https://`, or `file://`";
    }
    return std::nullopt;
}

bool is_reserved_package_name(std::string_view normalized_name) {
    // Зарезервированные имена инструментов управления пакетами (паритет с проверкой uv).
    return normalized_name == "uv" || normalized_name == "yv" ||
           normalized_name == "pip" || normalized_name == "setuptools" ||
           normalized_name == "wheel";
}

ToolUv ToolUv::from_toml_table(const ::toml::value& table, std::string_view section_name) {
    if (!table.is_table()) {
        throw std::runtime_error("Expected table for `" + std::string(section_name) + "`");
    }
    const auto& t = table.as_table();
    ToolUv uv;

    auto get_bool = [&](std::string_view k) -> std::optional<bool> {
        if (auto it = t.find(std::string(k)); it != t.end() && it->second.is_boolean()) {
            return it->second.as_boolean();
        }
        return std::nullopt;
    };
    auto get_str = [&](std::string_view k) -> std::optional<std::string> {
        if (auto it = t.find(std::string(k)); it != t.end() && it->second.is_string()) {
            return it->second.as_string().str;
        }
        return std::nullopt;
    };

    uv.managed = get_bool("managed");
    uv.package = get_bool("package");
    uv.no_build_isolation = get_bool("no-build-isolation");
    uv.compile_bytecode = get_bool("compile-bytecode");
    uv.index_strategy = get_str("index-strategy");
    uv.prerelease = get_str("prerelease");
    uv.resolution = get_str("resolution");
    uv.fork_strategy = get_str("fork-strategy");
    uv.exclude_newer = get_str("exclude-newer");
    uv.link_mode = get_str("link-mode");
    uv.python_preference = get_str("python-preference");
    uv.publish_url = get_str("publish-url");

    if (auto it = t.find("default-groups"); it != t.end()) {
        if (it->second.is_string() && it->second.as_string().str == "all") {
            uv.default_groups = DefaultGroups::all();
        } else if (it->second.is_array()) {
            std::vector<GroupName> groups;
            for (const auto& s : read_string_array(it->second, "default-groups")) {
                groups.push_back(GroupName::parse(s));
            }
            uv.default_groups = DefaultGroups::list(std::move(groups));
        } else {
            throw std::runtime_error("Expected array or \"all\" for `tool.uv.default-groups`");
        }
    }

    if (auto it = t.find("dev-dependencies"); it != t.end()) {
        uv.dev_dependencies = read_requirements(it->second, "dev-dependencies");
    }
    if (auto it = t.find("constraint-dependencies"); it != t.end()) {
        uv.constraint_dependencies = read_requirements(it->second, "constraint-dependencies");
    }
    if (auto it = t.find("override-dependencies"); it != t.end()) {
        uv.override_dependencies = read_requirements(it->second, "override-dependencies");
    }

    if (auto it = t.find("index"); it != t.end()) {
        if (it->second.is_array()) {
            for (const auto& elem : it->second.as_array()) {
                uv.index.push_back(parse_index_entry(elem));
            }
        } else {
            uv.index.push_back(parse_index_entry(it->second));
        }
    }
    if (auto it = t.find("extra-index-url"); it != t.end()) {
        uv.extra_index_url = parse_index_entry(it->second);
    }
    if (auto it = t.find("find-links"); it != t.end()) {
        uv.find_links = read_string_array(it->second, "find-links");
    }
    if (auto it = t.find("no-binary"); it != t.end()) {
        uv.no_binary = parse_disallowed_targets(it->second);
    }
    if (auto it = t.find("no-build"); it != t.end()) {
        uv.no_build = parse_disallowed_targets(it->second);
    }
    if (auto it = t.find("no-build-isolation-package"); it != t.end()) {
        for (const auto& s : read_string_array(it->second, "no-build-isolation-package")) {
            uv.no_build_isolation_package.push_back(PackageName::parse(s));
        }
    }
    if (auto it = t.find("environments"); it != t.end()) {
        for (const auto& s : read_string_array(it->second, "environments")) {
            uv.environments.push_back(MarkerTree::parse(s));
        }
    }
    if (auto it = t.find("required-environments"); it != t.end()) {
        for (const auto& s : read_string_array(it->second, "required-environments")) {
            uv.required_environments.push_back(MarkerTree::parse(s));
        }
    }

    // Таблица конфликтов [tool.uv.conflicts].
    if (auto it = t.find("conflicts"); it != t.end() && it->second.is_table()) {
        const auto& ct = it->second.as_table();
        for (const auto& [pkg_raw, sets_val] : ct) {
            if (!sets_val.is_array()) continue;
            auto pkg = PackageName::parse(pkg_raw);
            for (const auto& set_val : sets_val.as_array()) {
                if (!set_val.is_array()) continue;
                std::vector<yv::pypi::ConflictItem> items;
                for (const auto& item_val : set_val.as_array()) {
                    if (!item_val.is_string()) continue;
                    std::string s = item_val.as_string().str;
                    if (s.rfind("extra:", 0) == 0) {
                        items.push_back(yv::pypi::ConflictItem::make_extra(
                            pkg, ExtraName::parse(s.substr(6))));
                    } else if (s.rfind("group:", 0) == 0) {
                        items.push_back(yv::pypi::ConflictItem::make_group(
                            pkg, GroupName::parse(s.substr(6))));
                    }
                }
                if (!items.empty()) {
                    uv.conflicts.push(yv::pypi::ConflictSet(std::move(items)));
                }
            }
        }
    }

    // [tool.uv.sources]
    if (auto it = t.find("sources"); it != t.end() && it->second.is_table()) {
        for (const auto& [pkg_raw, src_val] : it->second.as_table()) {
            auto pkg = PackageName::parse(pkg_raw);
            uv.sources.emplace(pkg, Source::parse_toml_entry(pkg.as_str(), src_val));
        }
    }

    // [tool.uv.workspace]
    if (auto it = t.find("workspace"); it != t.end() && it->second.is_table()) {
        WorkspaceConfig ws_cfg;
        const auto& wt = it->second.as_table();
        if (auto m = wt.find("members"); m != wt.end()) {
            ws_cfg.members = read_string_array(m->second, "workspace.members");
        }
        if (auto e = wt.find("exclude"); e != wt.end()) {
            ws_cfg.exclude = read_string_array(e->second, "workspace.exclude");
        }
        uv.workspace = std::move(ws_cfg);
    }

    // [tool.uv.build-backend]
    if (auto it = t.find("build-backend"); it != t.end() && it->second.is_table()) {
        yv::build_backend::BuildBackendSettings bb;
        const auto& bt = it->second.as_table();
        if (auto mn = bt.find("module-name"); mn != bt.end() && mn->second.is_string()) {
            bb.module_name = mn->second.as_string().str;
        }
        if (auto mr = bt.find("module-root"); mr != bt.end() && mr->second.is_string()) {
            bb.module_root = mr->second.as_string().str;
        }
        if (auto de = bt.find("default-excludes"); de != bt.end() && de->second.is_boolean()) {
            bb.default_excludes = de->second.as_boolean();
        }
        if (auto ns = bt.find("namespace"); ns != bt.end() && ns->second.is_boolean()) {
            bb.namespace_pkg = ns->second.as_boolean();
        }
        if (auto bd = bt.find("built-data"); bd != bt.end() && bd->second.is_string()) {
            bb.built_data = bd->second.as_string().str;
        }
        auto read_globs = [&](std::string_view k, std::vector<yv::globfilter::PortableGlob>& dst) {
            if (auto g = bt.find(std::string(k)); g != bt.end()) {
                for (const auto& s : read_string_array(g->second, k)) {
                    dst.push_back(yv::globfilter::PortableGlob::parse(
                        s, yv::globfilter::PortableGlobParser::Uv));
                }
            }
        };
        read_globs("source-include", bb.source_include);
        read_globs("source-exclude", bb.source_exclude);
        read_globs("wheel-exclude", bb.wheel_exclude);
        read_globs("source-distribution-include", bb.sdist_include);
        read_globs("source-distribution-exclude", bb.sdist_exclude);
        for (const char* scheme : {"purelib", "platlib", "headers", "scripts", "data"}) {
            if (auto d = bt.find(scheme); d != bt.end() && d->second.is_string()) {
                if (auto parsed = yv::build_backend::parse_data_scheme(scheme)) {
                    bb.data_dirs[*parsed] = d->second.as_string().str;
                }
            }
        }
        uv.build_backend = std::move(bb);
    }

    return uv;
}

} // namespace yv::workspace
