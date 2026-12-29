// yv-settings/src/combine_sections.cpp: реализация слияния секционированных опций
// (TlsOptions, CacheOptions, NetworkOptions, PythonOptions, ResolverOptions,
// InstallOptions, PublishOptions, PipOptions).

#include "yv/settings/options.hpp"

namespace yv::settings {

TlsOptions TlsOptions::combine(const TlsOptions& other) const {
    // Самый высокоприоритетный файл, задавший любой из ключей TLS, выбирает все CA-хранилища.
    if (tls_ca_store.has_value() || system_certs.has_value()) {
        return *this;
    }
    return other;
}

CacheOptions CacheOptions::combine(const CacheOptions& other) const {
    CacheOptions out;
    out.no_cache = combine_opt_override(no_cache, other.no_cache);
    out.cache_dir = combine_opt_override(cache_dir, other.cache_dir);
    return out;
}

NetworkOptions NetworkOptions::combine(const NetworkOptions& other) const {
    NetworkOptions out;
    out.native_tls = combine_opt_override(native_tls, other.native_tls);
    out.allow_insecure_host = combine_opt_vec(allow_insecure_host, other.allow_insecure_host);
    out.concurrent_downloads = combine_opt_override(concurrent_downloads, other.concurrent_downloads);
    out.concurrent_builds = combine_opt_override(concurrent_builds, other.concurrent_builds);
    out.concurrent_installs = combine_opt_override(concurrent_installs, other.concurrent_installs);
    out.concurrent_cache_reads = combine_opt_override(concurrent_cache_reads, other.concurrent_cache_reads);
    out.tls = tls.combine(other.tls);
    return out;
}

PythonOptions PythonOptions::combine(const PythonOptions& other) const {
    PythonOptions out;
    out.managed_python = combine_opt_override(managed_python, other.managed_python);
    out.no_managed_python = combine_opt_override(no_managed_python, other.no_managed_python);
    out.python_preference = combine_opt_override(python_preference, other.python_preference);
    out.python_downloads = combine_opt_override(python_downloads, other.python_downloads);
    out.python_install_mirror = combine_opt_override(python_install_mirror, other.python_install_mirror);
    out.pypy_install_mirror = combine_opt_override(pypy_install_mirror, other.pypy_install_mirror);
    out.python_version = combine_opt_override(python_version, other.python_version);
    out.python_bin_dir = combine_opt_override(python_bin_dir, other.python_bin_dir);
    out.python_install_dir = combine_opt_override(python_install_dir, other.python_install_dir);
    out.python_arch = combine_opt_override(python_arch, other.python_arch);
    out.python_implementation = combine_opt_override(python_implementation, other.python_implementation);
    return out;
}

ResolverOptions ResolverOptions::combine(const ResolverOptions& other) const {
    ResolverOptions out;
    out.resolution = combine_opt_override(resolution, other.resolution);
    out.prerelease = combine_opt_override(prerelease, other.prerelease);
    out.prerelease_package = combine_opt_vec(prerelease_package, other.prerelease_package);
    out.fork_strategy = combine_opt_override(fork_strategy, other.fork_strategy);
    out.index_strategy = combine_opt_override(index_strategy, other.index_strategy);
    out.keyring_provider = combine_opt_override(keyring_provider, other.keyring_provider);
    out.exclude_newer = combine_opt_override(exclude_newer, other.exclude_newer);
    out.override_dependencies = combine_opt_vec(override_dependencies, other.override_dependencies);
    out.constraint_dependencies = combine_opt_vec(constraint_dependencies, other.constraint_dependencies);
    out.build_constraint_dependencies = combine_opt_vec(build_constraint_dependencies, other.build_constraint_dependencies);
    out.exclude_dependencies = combine_opt_vec(exclude_dependencies, other.exclude_dependencies);
    out.environments = combine_opt_vec(environments, other.environments);
    out.required_environments = combine_opt_vec(required_environments, other.required_environments);
    out.no_sources = combine_opt_override(no_sources, other.no_sources);
    out.no_sources_package = combine_opt_vec(no_sources_package, other.no_sources_package);
    out.torch_backend = combine_opt_override(torch_backend, other.torch_backend);
    out.required_version = combine_opt_override(required_version, other.required_version);
    out.python = combine_opt_override(python, other.python);
    out.system_python = combine_opt_override(system_python, other.system_python);
    out.break_system_packages = combine_opt_override(break_system_packages, other.break_system_packages);
    out.no_binary = combine_opt_vec(no_binary, other.no_binary);
    out.no_build = combine_opt_vec(no_build, other.no_build);
    out.no_build_package = combine_opt_vec(no_build_package, other.no_build_package);
    out.only_binary = combine_opt_vec(only_binary, other.only_binary);
    out.only_build = combine_opt_vec(only_build, other.only_build);
    return out;
}

InstallOptions InstallOptions::combine(const InstallOptions& other) const {
    InstallOptions out;
    out.compile_bytecode = combine_opt_override(compile_bytecode, other.compile_bytecode);
    out.link_mode = combine_opt_override(link_mode, other.link_mode);
    out.no_build_isolation = combine_opt_override(no_build_isolation, other.no_build_isolation);
    out.no_build_isolation_package = combine_opt_vec(no_build_isolation_package, other.no_build_isolation_package);
    out.reinstall = combine_opt_override(reinstall, other.reinstall);
    out.upgrade = combine_opt_override(upgrade, other.upgrade);
    out.config_settings = combine_opt_map_override(config_settings, other.config_settings);
    out.no_editable = combine_opt_override(no_editable, other.no_editable);
    return out;
}

PublishOptions PublishOptions::combine(const PublishOptions& other) const {
    PublishOptions out;
    out.publish_url = combine_opt_override(publish_url, other.publish_url);
    out.check_url = combine_opt_override(check_url, other.check_url);
    out.trusted_publishing = combine_opt_override(trusted_publishing, other.trusted_publishing);
    out.trusted_host = combine_opt_vec(trusted_host, other.trusted_host);
    return out;
}

PipOptions PipOptions::combine(const PipOptions& other) const {
    PipOptions out;
    out.index_url = combine_opt_override(index_url, other.index_url);
    out.extra_index_url = combine_opt_vec(extra_index_url, other.extra_index_url);
    out.index = combine_opt_vec(index, other.index);
    out.default_index = combine_opt_override(default_index, other.default_index);
    out.find_links = combine_opt_vec(find_links, other.find_links);
    out.no_index = combine_opt_override(no_index, other.no_index);
    out.index_strategy = combine_opt_override(index_strategy, other.index_strategy);
    out.keyring_provider = combine_opt_override(keyring_provider, other.keyring_provider);
    out.allow_insecure_host = combine_opt_vec(allow_insecure_host, other.allow_insecure_host);
    out.native_tls = combine_opt_override(native_tls, other.native_tls);
    out.offline = combine_opt_override(offline, other.offline);
    out.no_cache = combine_opt_override(no_cache, other.no_cache);
    out.cache_dir = combine_opt_override(cache_dir, other.cache_dir);
    out.preview = combine_opt_override(preview, other.preview);
    out.python_preference = combine_opt_override(python_preference, other.python_preference);
    out.python_downloads = combine_opt_override(python_downloads, other.python_downloads);
    out.managed_python = combine_opt_override(managed_python, other.managed_python);
    out.no_managed_python = combine_opt_override(no_managed_python, other.no_managed_python);
    out.system = combine_opt_override(system, other.system);
    out.break_system_packages = combine_opt_override(break_system_packages, other.break_system_packages);
    out.resolution = combine_opt_override(resolution, other.resolution);
    out.prerelease = combine_opt_override(prerelease, other.prerelease);
    out.fork_strategy = combine_opt_override(fork_strategy, other.fork_strategy);
    out.exclude_newer = combine_opt_override(exclude_newer, other.exclude_newer);
    out.link_mode = combine_opt_override(link_mode, other.link_mode);
    out.compile_bytecode = combine_opt_override(compile_bytecode, other.compile_bytecode);
    out.no_binary = combine_opt_vec(no_binary, other.no_binary);
    out.no_build = combine_opt_vec(no_build, other.no_build);
    out.no_build_isolation = combine_opt_override(no_build_isolation, other.no_build_isolation);
    out.no_build_isolation_package = combine_opt_vec(no_build_isolation_package, other.no_build_isolation_package);
    out.reinstall = combine_opt_override(reinstall, other.reinstall);
    out.upgrade = combine_opt_override(upgrade, other.upgrade);
    out.config_settings = combine_opt_map_override(config_settings, other.config_settings);
    out.concurrent_downloads = combine_opt_override(concurrent_downloads, other.concurrent_downloads);
    out.concurrent_builds = combine_opt_override(concurrent_builds, other.concurrent_builds);
    out.concurrent_installs = combine_opt_override(concurrent_installs, other.concurrent_installs);
    out.publish_url = combine_opt_override(publish_url, other.publish_url);
    out.check_url = combine_opt_override(check_url, other.check_url);
    out.torch_backend = combine_opt_override(torch_backend, other.torch_backend);
    out.required_version = combine_opt_override(required_version, other.required_version);
    out.exclude_dependencies = combine_opt_vec(exclude_dependencies, other.exclude_dependencies);
    out.override_dependencies = combine_opt_vec(override_dependencies, other.override_dependencies);
    out.constraint_dependencies = combine_opt_vec(constraint_dependencies, other.constraint_dependencies);
    out.environments = combine_opt_vec(environments, other.environments);
    out.required_environments = combine_opt_vec(required_environments, other.required_environments);
    return out;
}

} // namespace yv::settings
