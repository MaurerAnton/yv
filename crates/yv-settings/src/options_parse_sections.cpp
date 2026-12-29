// yv-settings/src/options_parse_sections.cpp: извлечение значений TOML-таблиц и разбор
// вложенных секций [pip], [resolver], [install], [publish], [python], [cache], [network], [tls].

#include "yv/settings/parse.hpp"

#include <set>
#include <sstream>

namespace yv::settings::detail {

namespace {

std::vector<std::string> extract_string_list_value(const ::toml::value& v) {
    std::vector<std::string> out;
    if (v.is_string()) {
        out.push_back(v.as_string().str);
        return out;
    }
    if (v.is_array()) {
        for (const auto& elem : v.as_array()) {
            if (elem.is_string()) {
                out.push_back(elem.as_string().str);
            }
        }
    }
    return out;
}

std::vector<yv::PackageName> extract_package_list_value(const ::toml::value& v) {
    std::vector<yv::PackageName> out;
    for (const auto& raw : extract_string_list_value(v)) {
        if (auto pkg = yv::PackageName::try_parse(raw); pkg.has_value()) {
            out.push_back(std::move(*pkg));
        }
    }
    return out;
}

std::vector<yv::Requirement> extract_requirement_list_value(const ::toml::value& v) {
    std::vector<yv::Requirement> out;
    for (const auto& raw : extract_string_list_value(v)) {
        try {
            out.push_back(yv::Requirement::parse(raw));
        } catch (...) {
            // Некорректные элементы пропускаются.
        }
    }
    return out;
}

yv::workspace::Index parse_index_value(const ::toml::value& val) {
    yv::workspace::Index idx;
    if (val.is_string()) {
        idx.url = val.as_string().str;
        return idx;
    }
    if (val.is_table()) {
        const auto& t = val.as_table();
        if (auto it = t.find("url"); it != t.end() && it->second.is_string()) idx.url = it->second.as_string().str;
        if (auto it = t.find("name"); it != t.end() && it->second.is_string()) idx.name = it->second.as_string().str;
        if (auto it = t.find("default"); it != t.end() && it->second.is_boolean()) idx.default_index = it->second.as_boolean();
        if (auto it = t.find("explicit"); it != t.end() && it->second.is_boolean()) idx.explicit_index = it->second.as_boolean();
        if (auto it = t.find("format"); it != t.end() && it->second.is_string()) idx.format = it->second.as_string().str;
        if (auto it = t.find("publish-url"); it != t.end() && it->second.is_string()) idx.publish_url = it->second.as_string().str;
    }
    return idx;
}

std::optional<std::vector<yv::workspace::Index>> parse_index_list_value(const ::toml::value& v) {
    std::vector<yv::workspace::Index> out;
    if (v.is_array()) {
        for (const auto& elem : v.as_array()) {
            out.push_back(parse_index_value(elem));
        }
        return out;
    }
    if (v.is_table() || v.is_string()) {
        out.push_back(parse_index_value(v));
        return out;
    }
    return std::nullopt;
}

std::optional<std::map<std::string, std::vector<std::string>>> parse_config_settings_table(
    const ::toml::value& v) {
    if (!v.is_table()) return std::nullopt;
    std::map<std::string, std::vector<std::string>> out;
    for (const auto& [pkg, entry] : v.as_table()) {
        out[pkg] = extract_string_list_value(entry);
    }
    return out;
}

std::optional<std::vector<std::string>> parse_tls_ca_store(const ::toml::value& v) {
    if (v.is_string()) {
        const auto s = v.as_string().str;
        std::vector<std::string> out;
        std::stringstream ss(s);
        std::string item;
        while (std::getline(ss, item, ',')) {
            if (!item.empty()) out.push_back(item);
        }
        return out;
    }
    if (v.is_array()) {
        return extract_string_list_value(v);
    }
    return std::nullopt;
}

void apply_other_subsections(const ::toml::table& sub,
                             std::string_view section,
                             const TomlReader& reader,
                             Options& out,
                             std::set<std::string>& known) {
    if (section == "resolver") {
        known = {"resolution", "prerelease", "fork-strategy", "index-strategy", "keyring-provider",
                 "exclude-newer", "override-dependencies", "constraint-dependencies",
                 "build-constraint-dependencies", "exclude-dependencies", "environments",
                 "required-environments", "no-sources", "no-sources-package", "torch-backend",
                 "required-version", "python", "system", "break-system-packages"};
        ResolverOptions r;
        r.resolution = reader.read_string(sub, "resolution");
        r.prerelease = reader.read_string(sub, "prerelease");
        r.fork_strategy = reader.read_string(sub, "fork-strategy");
        r.index_strategy = reader.read_string(sub, "index-strategy");
        r.keyring_provider = reader.read_string(sub, "keyring-provider");
        r.exclude_newer = reader.read_string(sub, "exclude-newer");
        r.override_dependencies = reader.read_requirement_array(sub, "override-dependencies");
        r.constraint_dependencies = reader.read_requirement_array(sub, "constraint-dependencies");
        r.build_constraint_dependencies = reader.read_requirement_array(sub, "build-constraint-dependencies");
        r.exclude_dependencies = reader.read_package_array(sub, "exclude-dependencies");
        r.environments = reader.read_string_array(sub, "environments");
        r.required_environments = reader.read_string_array(sub, "required-environments");
        r.no_sources = reader.read_bool(sub, "no-sources");
        r.no_sources_package = reader.read_package_array(sub, "no-sources-package");
        r.torch_backend = reader.read_string(sub, "torch-backend");
        r.required_version = reader.read_string(sub, "required-version");
        r.python = reader.read_string(sub, "python");
        r.system_python = reader.read_bool(sub, "system");
        r.break_system_packages = reader.read_bool(sub, "break-system-packages");
        out.resolver = std::move(r);
    } else if (section == "install") {
        known = {"compile-bytecode", "link-mode", "no-build-isolation", "no-build-isolation-package",
                 "reinstall", "upgrade", "config-settings", "no-editable"};
        InstallOptions ins;
        ins.compile_bytecode = reader.read_bool(sub, "compile-bytecode");
        ins.link_mode = reader.read_string(sub, "link-mode");
        ins.no_build_isolation = reader.read_bool(sub, "no-build-isolation");
        ins.no_build_isolation_package = reader.read_package_array(sub, "no-build-isolation-package");
        ins.reinstall = reader.read_bool(sub, "reinstall");
        ins.upgrade = reader.read_bool(sub, "upgrade");
        ins.config_settings = reader.read_config_settings(sub, "config-settings");
        ins.no_editable = reader.read_bool(sub, "no-editable");
        out.install = std::move(ins);
    } else if (section == "publish") {
        known = {"publish-url", "check-url", "trusted-publishing"};
        PublishOptions pub;
        pub.publish_url = reader.read_string(sub, "publish-url");
        pub.check_url = reader.read_string(sub, "check-url");
        pub.trusted_publishing = reader.read_bool(sub, "trusted-publishing");
        out.publish = std::move(pub);
    } else if (section == "python") {
        known = {"python-preference", "python-downloads", "managed-python", "no-managed-python",
                 "install-mirror", "pypy-install-mirror", "python-version", "bin-dir",
                 "install-dir", "arch", "implementation"};
        PythonOptions py;
        py.python_preference = reader.read_string(sub, "python-preference");
        py.python_downloads = reader.read_string(sub, "python-downloads");
        py.managed_python = reader.read_bool(sub, "managed-python");
        py.no_managed_python = reader.read_bool(sub, "no-managed-python");
        py.python_install_mirror = reader.read_string(sub, "install-mirror");
        py.pypy_install_mirror = reader.read_string(sub, "pypy-install-mirror");
        py.python_version = reader.read_string(sub, "python-version");
        py.python_bin_dir = reader.read_string(sub, "bin-dir");
        py.python_install_dir = reader.read_string(sub, "install-dir");
        py.python_arch = reader.read_string(sub, "arch");
        py.python_implementation = reader.read_string(sub, "implementation");
        out.python = std::move(py);
    } else if (section == "cache") {
        known = {"no-cache", "cache-dir"};
        CacheOptions c;
        c.no_cache = reader.read_bool(sub, "no-cache");
        c.cache_dir = reader.read_string(sub, "cache-dir");
        out.cache = std::move(c);
    } else if (section == "network") {
        known = {"native-tls", "allow-insecure-host", "concurrent-downloads",
                 "concurrent-builds", "concurrent-installs", "concurrent-cache-reads"};
        NetworkOptions n;
        n.native_tls = reader.read_bool(sub, "native-tls");
        n.allow_insecure_host = reader.read_string_array(sub, "allow-insecure-host");
        n.concurrent_downloads = reader.read_u32(sub, "concurrent-downloads");
        n.concurrent_builds = reader.read_u32(sub, "concurrent-builds");
        n.concurrent_installs = reader.read_u32(sub, "concurrent-installs");
        n.concurrent_cache_reads = reader.read_u32(sub, "concurrent-cache-reads");
        out.network = std::move(n);
    } else if (section == "tls") {
        known = {"tls-ca-store", "system-certs"};
        out.tls.system_certs = reader.read_bool(sub, "system-certs");
        if (auto it = sub.find("tls-ca-store"); it != sub.end()) {
            out.tls.tls_ca_store = parse_tls_ca_store(it->second);
        }
    }
}

} // namespace

void apply_subsection(const ::toml::table& sub,
                      std::string_view section,
                      std::string_view origin_name,
                      const TomlReader& reader,
                      Options& out) {
    std::set<std::string> known;
    if (section == "pip") {
        apply_pip_subsection(sub, reader, out, known);
    } else {
        apply_other_subsections(sub, section, reader, out, known);
        if (known.empty()) return;
    }
    for (const auto& [k, _] : sub) {
        if (known.find(k) == known.end()) {
            reader.warn_unknown(k, origin_name, section);
        }
    }
}

// ============================================================================
// TomlReader
// ============================================================================

void TomlReader::warn_unknown(std::string_view key, std::string_view origin_name, std::string_view section) const {
    if (!warnings) return;
    std::string msg = "Ignoring unknown setting `";
    if (!section.empty()) {
        msg += section;
        msg += ".";
    }
    msg += key;
    msg += "` in `";
    msg += origin_name;
    msg += "`";
    warnings->push_back(std::move(msg));
}

void TomlReader::warn_invalid(std::string_view key, std::string_view detail) const {
    if (!warnings) return;
    warnings->push_back("Invalid value for setting `" + std::string(key) + "`: " + std::string(detail));
}

void TomlReader::warn_ignored(std::string_view key, std::string_view origin_name) const {
    if (!warnings) return;
    warnings->push_back("Ignoring invalid value for `" + std::string(key) + "` in `" + std::string(origin_name) + "`");
}

std::optional<std::string> TomlReader::read_string(const ::toml::table& tbl, std::string_view key) const {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return std::nullopt;
    if (!it->second.is_string()) {
        warn_invalid(key, "expected string");
        return std::nullopt;
    }
    return it->second.as_string().str;
}

std::optional<bool> TomlReader::read_bool(const ::toml::table& tbl, std::string_view key) const {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return std::nullopt;
    if (!it->second.is_boolean()) {
        warn_invalid(key, "expected boolean");
        return std::nullopt;
    }
    return it->second.as_boolean();
}

std::optional<std::uint32_t> TomlReader::read_u32(const ::toml::table& tbl, std::string_view key) const {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return std::nullopt;
    if (!it->second.is_integer()) {
        warn_invalid(key, "expected integer");
        return std::nullopt;
    }
    const auto v = it->second.as_integer().get();
    if (v < 0) {
        warn_invalid(key, "expected non-negative integer");
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(v);
}

std::optional<std::vector<std::string>> TomlReader::read_string_array(const ::toml::table& tbl, std::string_view key) const {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return std::nullopt;
    if (!it->second.is_array() && !it->second.is_string()) {
        warn_invalid(key, "expected array of strings");
        return std::nullopt;
    }
    return extract_string_list_value(it->second);
}

std::optional<std::vector<yv::PackageName>> TomlReader::read_package_array(const ::toml::table& tbl, std::string_view key) const {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return std::nullopt;
    if (!it->second.is_array() && !it->second.is_string()) {
        warn_invalid(key, "expected array of package names");
        return std::nullopt;
    }
    return extract_package_list_value(it->second);
}

std::optional<std::vector<yv::Requirement>> TomlReader::read_requirement_array(const ::toml::table& tbl, std::string_view key) const {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return std::nullopt;
    if (!it->second.is_array()) {
        warn_invalid(key, "expected array of PEP 508 requirements");
        return std::nullopt;
    }
    return extract_requirement_list_value(it->second);
}

std::optional<std::map<std::string, std::vector<std::string>>> TomlReader::read_config_settings(const ::toml::table& tbl, std::string_view key) const {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return std::nullopt;
    if (!it->second.is_table()) {
        warn_invalid(key, "expected table of config settings");
        return std::nullopt;
    }
    return parse_config_settings_table(it->second);
}

std::optional<std::vector<yv::workspace::Index>> TomlReader::read_indexes(const ::toml::table& tbl, std::string_view key) const {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return std::nullopt;
    auto res = parse_index_list_value(it->second);
    if (!res.has_value()) {
        warn_invalid(key, "expected index table or array of indexes");
    }
    return res;
}

std::optional<yv::workspace::Index> TomlReader::read_single_index(const ::toml::table& tbl, std::string_view key) const {
    auto it = tbl.find(std::string(key));
    if (it == tbl.end()) return std::nullopt;
    if (!it->second.is_table() && !it->second.is_string()) {
        warn_invalid(key, "expected index table or URL string");
        return std::nullopt;
    }
    return parse_index_value(it->second);
}

} // namespace yv::settings::detail
