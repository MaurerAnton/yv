// yv-settings/src/options_parse.cpp: разбор корневых TOML-таблиц (uv.toml / yv.toml / pyproject.toml)
// и служебные утилиты чтения файлов.

#include "yv/settings/parse.hpp"

#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace yv::settings::detail {

namespace {

std::optional<std::vector<std::string>> parse_tls_ca_store(const ::toml::value& v) {
    std::vector<std::string> out;
    if (v.is_string()) {
        std::stringstream ss(v.as_string().str);
        std::string item;
        while (std::getline(ss, item, ',')) {
            if (!item.empty()) out.push_back(item);
        }
        return out;
    }
    if (v.is_array()) {
        for (const auto& elem : v.as_array()) {
            if (elem.is_string()) out.push_back(elem.as_string().str);
        }
        return out;
    }
    return std::nullopt;
}

} // namespace

Options parse_options_table(const ::toml::table& tbl,
                            std::string_view origin_name,
                            bool is_pyproject_section) {
    Options out;
    out.origin = std::string(origin_name);
    TomlReader reader{&out.unknown_keys};

    std::set<std::string> known = {
        "index-url", "extra-index-url", "index", "default-index", "find-links", "no-index",
        "index-strategy", "keyring-provider", "allow-insecure-host", "native-tls",
        "tls-ca-store", "system-certs", "offline", "no-cache", "cache-dir", "preview",
        "python-preference", "python-downloads", "managed-python", "no-managed-python",
        "python-install-mirror", "pypy-install-mirror", "resolution", "prerelease",
        "fork-strategy", "exclude-newer", "override-dependencies", "constraint-dependencies",
        "exclude-dependencies", "environments", "required-environments", "default-groups",
        "no-sources", "link-mode", "compile-bytecode", "no-binary", "no-build",
        "no-build-isolation", "no-build-isolation-package", "reinstall", "upgrade",
        "config-settings", "concurrent-downloads", "concurrent-builds", "concurrent-installs",
        "publish-url", "check-url", "torch-backend", "required-version",
        "no-config", "no-system-config",
        "pip", "resolver", "install", "publish", "python", "cache", "network", "tls",
    };
    if (is_pyproject_section) {
        known.insert({"managed", "package", "dev-dependencies", "dependency-groups",
                      "dependency-groups-requires-python", "conflicts", "sources",
                      "workspace", "build-backend"});
    }

    out.index_url = reader.read_string(tbl, "index-url");
    out.extra_index_url = reader.read_string_array(tbl, "extra-index-url");
    out.index = reader.read_indexes(tbl, "index");
    out.default_index = reader.read_single_index(tbl, "default-index");
    out.find_links = reader.read_string_array(tbl, "find-links");
    out.no_index = reader.read_bool(tbl, "no-index");

    out.index_strategy = reader.read_string(tbl, "index-strategy");
    out.keyring_provider = reader.read_string(tbl, "keyring-provider");
    out.allow_insecure_host = reader.read_string_array(tbl, "allow-insecure-host");
    out.native_tls = reader.read_bool(tbl, "native-tls");
    out.offline = reader.read_bool(tbl, "offline");
    out.no_cache = reader.read_bool(tbl, "no-cache");
    out.cache_dir = reader.read_string(tbl, "cache-dir");

    out.preview = reader.read_bool(tbl, "preview");
    out.python_preference = reader.read_string(tbl, "python-preference");
    out.python_downloads = reader.read_string(tbl, "python-downloads");
    out.managed_python = reader.read_bool(tbl, "managed-python");
    out.no_managed_python = reader.read_bool(tbl, "no-managed-python");
    out.python_install_mirror = reader.read_string(tbl, "python-install-mirror");
    out.pypy_install_mirror = reader.read_string(tbl, "pypy-install-mirror");

    out.resolution = reader.read_string(tbl, "resolution");
    out.prerelease = reader.read_string(tbl, "prerelease");
    out.fork_strategy = reader.read_string(tbl, "fork-strategy");
    out.exclude_newer = reader.read_string(tbl, "exclude-newer");
    out.override_dependencies = reader.read_requirement_array(tbl, "override-dependencies");
    out.constraint_dependencies = reader.read_requirement_array(tbl, "constraint-dependencies");
    out.exclude_dependencies = reader.read_package_array(tbl, "exclude-dependencies");
    out.environments = reader.read_string_array(tbl, "environments");
    out.required_environments = reader.read_string_array(tbl, "required-environments");
    out.default_groups = reader.read_string_array(tbl, "default-groups");
    out.no_sources = reader.read_bool(tbl, "no-sources");

    out.link_mode = reader.read_string(tbl, "link-mode");
    out.compile_bytecode = reader.read_bool(tbl, "compile-bytecode");
    out.no_binary = reader.read_package_array(tbl, "no-binary");
    out.no_build = reader.read_package_array(tbl, "no-build");
    out.no_build_isolation = reader.read_bool(tbl, "no-build-isolation");
    out.no_build_isolation_package = reader.read_package_array(tbl, "no-build-isolation-package");
    out.reinstall = reader.read_bool(tbl, "reinstall");
    out.upgrade = reader.read_bool(tbl, "upgrade");
    out.config_settings = reader.read_config_settings(tbl, "config-settings");

    out.concurrent_downloads = reader.read_u32(tbl, "concurrent-downloads");
    out.concurrent_builds = reader.read_u32(tbl, "concurrent-builds");
    out.concurrent_installs = reader.read_u32(tbl, "concurrent-installs");

    out.publish_url = reader.read_string(tbl, "publish-url");
    out.check_url = reader.read_string(tbl, "check-url");
    out.torch_backend = reader.read_string(tbl, "torch-backend");
    out.required_version = reader.read_string(tbl, "required-version");
    out.no_config = reader.read_bool(tbl, "no-config");
    out.no_system_config = reader.read_bool(tbl, "no-system-config");

    out.tls.system_certs = reader.read_bool(tbl, "system-certs");
    if (auto it = tbl.find("tls-ca-store"); it != tbl.end()) {
        out.tls.tls_ca_store = parse_tls_ca_store(it->second);
    }

    static constexpr std::string_view kSubsections[] = {
        "pip", "resolver", "install", "publish", "python", "cache", "network", "tls"
    };
    for (auto sec : kSubsections) {
        auto it = tbl.find(std::string(sec));
        if (it != tbl.end() && it->second.is_table()) {
            apply_subsection(it->second.as_table(), sec, origin_name, reader, out);
        }
    }

    for (const auto& [k, _] : tbl) {
        if (known.find(k) == known.end()) {
            reader.warn_unknown(k, origin_name);
        }
    }

    return out;
}

::toml::table parse_toml_or_throw(std::string_view content, std::string_view origin_name) {
    try {
        auto parsed = ::toml::parse_str(std::string(content));
        if (!parsed.is_table()) {
            throw std::runtime_error("Failed to parse `" + std::string(origin_name) + "`: expected TOML table");
        }
        return parsed.as_table();
    } catch (const std::exception& e) {
        throw std::runtime_error("Failed to parse `" + std::string(origin_name) + "`: " + e.what());
    }
}

std::optional<std::string> try_read_file(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec) return std::nullopt;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return std::nullopt;
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

Options parse_uv_toml_table(const ::toml::table& root, std::string_view origin_name) {
    return parse_options_table(root, origin_name, false);
}

std::optional<Options> parse_pyproject_table(const ::toml::table& root,
                                             std::filesystem::path* origin_out) {
    auto tool_it = root.find("tool");
    if (tool_it == root.end() || !tool_it->second.is_table()) return std::nullopt;
    const auto& tool_tbl = tool_it->second.as_table();
    std::string_view key = "tool.uv";
    auto section_it = tool_tbl.find("uv");
    if (section_it == tool_tbl.end() || !section_it->second.is_table()) {
        key = "tool.yv";
        section_it = tool_tbl.find("yv");
        if (section_it == tool_tbl.end() || !section_it->second.is_table()) return std::nullopt;
    }
    if (origin_out) *origin_out = std::filesystem::path(std::string(key));
    return parse_options_table(section_it->second.as_table(), key, true);
}

void collect_masked_fields_warnings(const std::filesystem::path& dir,
                                    std::vector<std::string>* warnings) {
    if (!warnings) return;
    const auto pyproject_path = dir / "pyproject.toml";
    auto content = try_read_file(pyproject_path);
    if (!content.has_value()) return;
    try {
        auto tbl = parse_toml_or_throw(*content, pyproject_path.string());
        auto tool_it = tbl.find("tool");
        if (tool_it == tbl.end() || !tool_it->second.is_table()) return;
        const auto& tool_tbl = tool_it->second.as_table();
        std::string_view section_key = "uv";
        auto sec_it = tool_tbl.find("uv");
        if (sec_it == tool_tbl.end() || !sec_it->second.is_table()) {
            section_key = "yv";
            sec_it = tool_tbl.find("yv");
            if (sec_it == tool_tbl.end() || !sec_it->second.is_table()) return;
        }
        for (const auto& [k, _] : sec_it->second.as_table()) {
            warnings->push_back("Ignoring `tool." + std::string(section_key) + "." + k +
                                "` in `" + pyproject_path.string() +
                                "` because a local `uv.toml` or `yv.toml` was found");
        }
    } catch (...) {
        // Ошибки разбора pyproject.toml на этапе сбора предупреждений подавляются.
    }
}

} // namespace yv::settings::detail
