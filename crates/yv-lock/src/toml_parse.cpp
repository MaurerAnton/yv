// Разбор TOML-документа `uv.lock` v1 через toml11.

#include "yv/lock/toml_codec.hpp"

#include <toml.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace yv::lock {

namespace {

using toml_table = ::toml::table;

bool dep_less(const Dependency& a, const Dependency& b) {
    std::string na = yv::PackageName::normalize(a.name);
    std::string nb = yv::PackageName::normalize(b.name);
    if (na != nb) return na < nb;
    if (a.version != b.version) return a.version < b.version;
    if (a.extra != b.extra) return a.extra < b.extra;
    return a.marker < b.marker;
}

std::string get_str(const toml_table& tbl, std::string_view key) {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return {};
    if (!it->second.is_string()) {
        throw LockParseError("Expected string value for key `" + std::string(key) + "`");
    }
    return it->second.as_string();
}

std::optional<std::string> get_opt_str(const toml_table& tbl, std::string_view key) {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return std::nullopt;
    if (!it->second.is_string()) {
        throw LockParseError("Expected string value for key `" + std::string(key) + "`");
    }
    return it->second.as_string();
}

std::optional<std::uint64_t> get_opt_uint(const toml_table& tbl, std::string_view key) {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return std::nullopt;
    if (it->second.is_integer()) {
        auto v = it->second.as_integer();
        return v >= 0 ? std::optional<std::uint64_t>(static_cast<std::uint64_t>(v)) : std::nullopt;
    }
    throw LockParseError("Expected integer value for key `" + std::string(key) + "`");
}

std::vector<std::string> get_str_array(const toml_table& tbl, std::string_view key) {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return {};
    if (!it->second.is_array()) {
        throw LockParseError("Expected array of strings for key `" + std::string(key) + "`");
    }
    std::vector<std::string> out;
    for (const auto& elem : it->second.as_array()) {
        if (!elem.is_string()) {
            throw LockParseError("Expected string element in array `" + std::string(key) + "`");
        }
        out.push_back(elem.as_string());
    }
    return out;
}

Source parse_source_table(const toml_table& tbl) {
    static constexpr struct {
        const char* key;
        Source::Kind kind;
    } kKnown[] = {
        {"registry", Source::Kind::Registry},
        {"virtual", Source::Kind::Virtual},
        {"editable", Source::Kind::Editable},
        {"directory", Source::Kind::Directory},
        {"path", Source::Kind::Path},
        {"git", Source::Kind::Git},
        {"url", Source::Kind::Url},
    };
    Source src;
    bool found = false;
    for (const auto& entry : kKnown) {
        if (auto it = tbl.find(entry.key); it != tbl.end()) {
            if (!it->second.is_string()) {
                throw LockParseError("Expected string value for source key `" +
                                     std::string(entry.key) + "`");
            }
            src.kind = entry.kind;
            src.value = it->second.as_string();
            found = true;
            break;
        }
    }
    if (!found) {
        throw LockParseError("Missing source kind in `source` inline table");
    }
    src.subdirectory = get_opt_str(tbl, "subdirectory");
    return src;
}

Dependency parse_dependency_table(const toml_table& tbl, bool allow_specifier) {
    Dependency dep;
    dep.name = get_str(tbl, "name");
    if (dep.name.empty()) {
        throw LockParseError("Dependency is missing required `name` field");
    }
    dep.version = get_opt_str(tbl, "version");
    dep.marker = get_opt_str(tbl, "marker");
    if (allow_specifier) {
        dep.specifier = get_opt_str(tbl, "specifier");
    }
    dep.extra = get_str_array(tbl, "extra");
    if (auto it = tbl.find("source"); it != tbl.end() && it->second.is_table()) {
        dep.source = parse_source_table(it->second.as_table());
    } else if (allow_specifier && !dep.source.has_value()) {
        // В `[package.metadata] requires-dist` источник может быть задан флагами editable/directory/git/url/path.
        if (auto s = get_opt_str(tbl, "editable")) dep.source = Source::editable(*s);
        else if (auto s = get_opt_str(tbl, "directory")) dep.source = Source::directory(*s);
        else if (auto s = get_opt_str(tbl, "git")) dep.source = Source::git(*s);
        else if (auto s = get_opt_str(tbl, "url")) dep.source = Source::url(*s);
        else if (auto s = get_opt_str(tbl, "path")) dep.source = Source::path(*s);
    }
    return dep;
}

std::vector<Dependency> parse_dependency_array(const ::toml::value& val, std::string_view ctx,
                                               bool allow_specifier = false) {
    if (!val.is_array()) {
        throw LockParseError("Expected array of dependency tables in `" + std::string(ctx) + "`");
    }
    std::vector<Dependency> out;
    for (const auto& elem : val.as_array()) {
        if (!elem.is_table()) {
            throw LockParseError("Expected dependency table in `" + std::string(ctx) + "`");
        }
        out.push_back(parse_dependency_table(elem.as_table(), allow_specifier));
    }
    return out;
}

std::map<std::string, std::vector<Dependency>> parse_dep_map(const toml_table& tbl,
                                                             std::string_view ctx,
                                                             bool allow_specifier = false) {
    std::map<std::string, std::vector<Dependency>> out;
    for (const auto& [key, val] : tbl) {
        out.emplace(std::string(key),
                    parse_dependency_array(val, ctx, allow_specifier));
    }
    return out;
}

Wheel parse_wheel_table(const toml_table& tbl) {
    Wheel w;
    w.url = get_str(tbl, "url");
    if (w.url.empty()) {
        throw LockParseError("Wheel entry is missing `url`");
    }
    w.hash = get_str(tbl, "hash");
    w.size = get_opt_uint(tbl, "size");
    if (auto ut = get_opt_str(tbl, "upload-time")) {
        w.upload_time = *ut;
    } else {
        w.upload_time = get_opt_str(tbl, "upload_time");
    }
    return w;
}

Sdist parse_sdist_table(const toml_table& tbl) {
    Sdist s;
    s.url = get_str(tbl, "url");
    s.hash = get_str(tbl, "hash");
    s.size = get_opt_uint(tbl, "size");
    if (auto ut = get_opt_str(tbl, "upload-time")) {
        s.upload_time = *ut;
    } else {
        s.upload_time = get_opt_str(tbl, "upload_time");
    }
    s.path = get_opt_str(tbl, "path");
    return s;
}

PackageMetadata parse_metadata_table(const toml_table& tbl) {
    PackageMetadata meta;
    if (auto it = tbl.find("requires-dist"); it != tbl.end()) {
        meta.requires_dist = parse_dependency_array(it->second, "package.metadata.requires-dist", true);
        std::sort(meta.requires_dist.begin(), meta.requires_dist.end(), dep_less);
    }
    if (auto it = tbl.find("requires-dev"); it != tbl.end() && it->second.is_table()) {
        meta.requires_dev = parse_dep_map(it->second.as_table(), "package.metadata.requires-dev", true);
        for (auto& [grp, deps] : meta.requires_dev) {
            std::sort(deps.begin(), deps.end(), dep_less);
        }
    }
    meta.provides_extras = get_str_array(tbl, "provides-extras");
    std::sort(meta.provides_extras.begin(), meta.provides_extras.end());
    return meta;
}

Package parse_package_table(const toml_table& tbl) {
    Package pkg;
    pkg.name = get_str(tbl, "name");
    if (pkg.name.empty()) {
        throw LockParseError("Package entry is missing `name`");
    }
    pkg.version = get_str(tbl, "version");
    if (auto it = tbl.find("source"); it != tbl.end() && it->second.is_table()) {
        pkg.source = parse_source_table(it->second.as_table());
    } else {
        pkg.source = Source::registry();
    }
    if (auto it = tbl.find("dependencies"); it != tbl.end()) {
        pkg.dependencies = parse_dependency_array(it->second, "package.dependencies");
        std::sort(pkg.dependencies.begin(), pkg.dependencies.end(), dep_less);
    }
    if (auto it = tbl.find("optional-dependencies"); it != tbl.end() && it->second.is_table()) {
        pkg.optional_dependencies = parse_dep_map(it->second.as_table(), "optional-dependencies");
        for (auto& [extra, deps] : pkg.optional_dependencies) {
            std::sort(deps.begin(), deps.end(), dep_less);
        }
    }
    if (auto it = tbl.find("dev-dependencies"); it != tbl.end() && it->second.is_table()) {
        pkg.dev_dependencies = parse_dep_map(it->second.as_table(), "dev-dependencies");
        for (auto& [grp, deps] : pkg.dev_dependencies) {
            std::sort(deps.begin(), deps.end(), dep_less);
        }
    }
    if (auto it = tbl.find("sdist"); it != tbl.end() && it->second.is_table()) {
        pkg.sdist = parse_sdist_table(it->second.as_table());
    }
    if (auto it = tbl.find("wheels"); it != tbl.end()) {
        if (!it->second.is_array()) {
            throw LockParseError("Expected array for `package.wheels`");
        }
        for (const auto& elem : it->second.as_array()) {
            if (!elem.is_table()) {
                throw LockParseError("Expected table element in `package.wheels`");
            }
            pkg.wheels.push_back(parse_wheel_table(elem.as_table()));
        }
        std::sort(pkg.wheels.begin(), pkg.wheels.end());
    }
    if (auto it = tbl.find("metadata"); it != tbl.end() && it->second.is_table()) {
        pkg.metadata = parse_metadata_table(it->second.as_table());
    }
    pkg.resolution_markers = get_str_array(tbl, "resolution-markers");
    return pkg;
}

Manifest parse_manifest_table(const toml_table& tbl) {
    Manifest m;
    m.members = get_str_array(tbl, "members");
    m.exclude_newer = get_opt_str(tbl, "exclude-newer");
    m.requirements = get_str_array(tbl, "requirements");
    if (auto it = tbl.find("dependency-groups"); it != tbl.end() && it->second.is_table()) {
        for (const auto& [k, v] : it->second.as_table()) {
            m.dependency_groups.emplace(std::string(k), get_str_array(it->second.as_table(), k));
        }
    }
    return m;
}

LockOptions parse_options_table(const toml_table& tbl) {
    LockOptions opt;
    opt.exclude_newer = get_opt_str(tbl, "exclude-newer");
    opt.fork_strategy = get_str(tbl, "fork-strategy");
    opt.prerelease = get_str(tbl, "prerelease");
    opt.resolution_mode = get_str(tbl, "resolution-mode");
    return opt;
}

} // namespace

Lock parse_lock_toml(std::string_view content) {
    ::toml::value root_val;
    try {
        root_val = ::toml::parse_str(std::string(content));
    } catch (const std::exception& e) {
        throw LockParseError(std::string("Failed to parse `uv.lock`: ") + e.what());
    }
    if (!root_val.is_table()) {
        throw LockParseError("`uv.lock` root must be a TOML table");
    }
    const auto& root = root_val.as_table();

    Lock lock;
    if (auto it = root.find("version"); it != root.end()) {
        if (!it->second.is_integer()) {
            throw LockParseError("Expected integer `version` in `uv.lock`");
        }
        auto v = it->second.as_integer();
        if (v != static_cast<int64_t>(LOCK_VERSION)) {
            throw LockParseError("Unsupported `uv.lock` version: " + std::to_string(v) +
                                 " (expected " + std::to_string(LOCK_VERSION) + ")");
        }
        lock.version = static_cast<std::uint32_t>(v);
    }
    if (auto it = root.find("revision"); it != root.end()) {
        if (!it->second.is_integer()) {
            throw LockParseError("Expected integer `revision` in `uv.lock`");
        }
        lock.revision = static_cast<std::uint32_t>(it->second.as_integer());
    }
    lock.requires_python = get_opt_str(root, "requires-python");
    lock.resolution_markers = get_str_array(root, "resolution-markers");
    lock.supported_environments = get_str_array(root, "supported-environments");
    lock.required_environments = get_str_array(root, "required-environments");

    if (auto it = root.find("options"); it != root.end() && it->second.is_table()) {
        lock.options = parse_options_table(it->second.as_table());
    }
    if (auto it = root.find("manifest"); it != root.end() && it->second.is_table()) {
        lock.manifest = parse_manifest_table(it->second.as_table());
    }
    if (auto it = root.find("package"); it != root.end()) {
        if (!it->second.is_array()) {
            throw LockParseError("Expected array of tables for `package` in `uv.lock`");
        }
        for (const auto& elem : it->second.as_array()) {
            if (!elem.is_table()) {
                throw LockParseError("Expected table element in `package`");
            }
            lock.packages.push_back(parse_package_table(elem.as_table()));
        }
        std::sort(lock.packages.begin(), lock.packages.end());
    }
    return lock;
}

Lock Lock_from_toml(std::string_view content) {
    return parse_lock_toml(content);
}

} // namespace yv::lock
