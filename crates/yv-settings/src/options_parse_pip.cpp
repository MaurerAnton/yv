// yv-settings/src/options_parse_pip.cpp: разбор вложенной секции [pip] из uv.toml / [tool.uv].

#include "yv/settings/parse.hpp"

#include <set>

namespace yv::settings::detail {

void apply_pip_subsection(const ::toml::table& sub,
                          const TomlReader& reader,
                          Options& out,
                          std::set<std::string>& known) {
    known = {
        "index-url", "extra-index-url", "index", "default-index", "find-links", "no-index",
        "index-strategy", "keyring-provider", "allow-insecure-host", "native-tls", "offline",
        "no-cache", "cache-dir", "preview", "python-preference", "python-downloads",
        "managed-python", "no-managed-python", "system", "break-system-packages",
        "resolution", "prerelease", "fork-strategy", "exclude-newer", "link-mode",
        "compile-bytecode", "no-binary", "no-build", "no-build-isolation",
        "no-build-isolation-package", "reinstall", "upgrade", "config-settings",
        "concurrent-downloads", "concurrent-builds", "concurrent-installs",
        "publish-url", "check-url", "torch-backend", "required-version",
        "exclude-dependencies", "override-dependencies", "constraint-dependencies",
        "environments", "required-environments",
    };
    PipOptions p;
    p.index_url = reader.read_string(sub, "index-url");
    p.extra_index_url = reader.read_string_array(sub, "extra-index-url");
    p.index = reader.read_indexes(sub, "index");
    p.default_index = reader.read_single_index(sub, "default-index");
    p.find_links = reader.read_string_array(sub, "find-links");
    p.no_index = reader.read_bool(sub, "no-index");
    p.index_strategy = reader.read_string(sub, "index-strategy");
    p.keyring_provider = reader.read_string(sub, "keyring-provider");
    p.allow_insecure_host = reader.read_string_array(sub, "allow-insecure-host");
    p.native_tls = reader.read_bool(sub, "native-tls");
    p.offline = reader.read_bool(sub, "offline");
    p.no_cache = reader.read_bool(sub, "no-cache");
    p.cache_dir = reader.read_string(sub, "cache-dir");
    p.preview = reader.read_bool(sub, "preview");
    p.python_preference = reader.read_string(sub, "python-preference");
    p.python_downloads = reader.read_string(sub, "python-downloads");
    p.managed_python = reader.read_bool(sub, "managed-python");
    p.no_managed_python = reader.read_bool(sub, "no-managed-python");
    p.system = reader.read_bool(sub, "system");
    p.break_system_packages = reader.read_bool(sub, "break-system-packages");
    p.resolution = reader.read_string(sub, "resolution");
    p.prerelease = reader.read_string(sub, "prerelease");
    p.fork_strategy = reader.read_string(sub, "fork-strategy");
    p.exclude_newer = reader.read_string(sub, "exclude-newer");
    p.link_mode = reader.read_string(sub, "link-mode");
    p.compile_bytecode = reader.read_bool(sub, "compile-bytecode");
    p.no_binary = reader.read_package_array(sub, "no-binary");
    p.no_build = reader.read_package_array(sub, "no-build");
    p.no_build_isolation = reader.read_bool(sub, "no-build-isolation");
    p.no_build_isolation_package = reader.read_package_array(sub, "no-build-isolation-package");
    p.reinstall = reader.read_bool(sub, "reinstall");
    p.upgrade = reader.read_bool(sub, "upgrade");
    p.config_settings = reader.read_config_settings(sub, "config-settings");
    p.concurrent_downloads = reader.read_u32(sub, "concurrent-downloads");
    p.concurrent_builds = reader.read_u32(sub, "concurrent-builds");
    p.concurrent_installs = reader.read_u32(sub, "concurrent-installs");
    p.publish_url = reader.read_string(sub, "publish-url");
    p.check_url = reader.read_string(sub, "check-url");
    p.torch_backend = reader.read_string(sub, "torch-backend");
    p.required_version = reader.read_string(sub, "required-version");
    p.exclude_dependencies = reader.read_package_array(sub, "exclude-dependencies");
    p.override_dependencies = reader.read_requirement_array(sub, "override-dependencies");
    p.constraint_dependencies = reader.read_requirement_array(sub, "constraint-dependencies");
    p.environments = reader.read_string_array(sub, "environments");
    p.required_environments = reader.read_string_array(sub, "required-environments");
    out.pip = std::move(p);
}

} // namespace yv::settings::detail
