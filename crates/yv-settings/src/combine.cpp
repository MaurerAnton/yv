// yv-settings/src/combine.cpp: реализация слияния корневой структуры Options.

#include "yv/settings/options.hpp"

namespace yv::settings {

Options Options::combine(const Options& other) const {
    Options out;
    // Источники пакетов
    out.index_url = combine_opt_override(index_url, other.index_url);
    out.extra_index_url = combine_opt_vec(extra_index_url, other.extra_index_url);
    out.index = combine_opt_vec(index, other.index);
    out.default_index = combine_opt_override(default_index, other.default_index);
    out.find_links = combine_opt_vec(find_links, other.find_links);
    out.no_index = combine_opt_override(no_index, other.no_index);

    // Индексы, аутентификация, сеть и кэш
    out.index_strategy = combine_opt_override(index_strategy, other.index_strategy);
    out.keyring_provider = combine_opt_override(keyring_provider, other.keyring_provider);
    out.allow_insecure_host = combine_opt_vec(allow_insecure_host, other.allow_insecure_host);
    out.native_tls = combine_opt_override(native_tls, other.native_tls);
    out.offline = combine_opt_override(offline, other.offline);
    out.no_cache = combine_opt_override(no_cache, other.no_cache);
    out.cache_dir = combine_opt_override(cache_dir, other.cache_dir);

    // Preview и Python
    out.preview = combine_opt_override(preview, other.preview);
    out.python_preference = combine_opt_override(python_preference, other.python_preference);
    out.python_downloads = combine_opt_override(python_downloads, other.python_downloads);
    out.managed_python = combine_opt_override(managed_python, other.managed_python);
    out.no_managed_python = combine_opt_override(no_managed_python, other.no_managed_python);
    out.python_install_mirror = combine_opt_override(python_install_mirror, other.python_install_mirror);
    out.pypy_install_mirror = combine_opt_override(pypy_install_mirror, other.pypy_install_mirror);

    // Резолвинг и зависимости
    out.resolution = combine_opt_override(resolution, other.resolution);
    out.prerelease = combine_opt_override(prerelease, other.prerelease);
    out.fork_strategy = combine_opt_override(fork_strategy, other.fork_strategy);
    out.exclude_newer = combine_opt_override(exclude_newer, other.exclude_newer);
    out.override_dependencies = combine_opt_vec(override_dependencies, other.override_dependencies);
    out.constraint_dependencies = combine_opt_vec(constraint_dependencies, other.constraint_dependencies);
    out.exclude_dependencies = combine_opt_vec(exclude_dependencies, other.exclude_dependencies);
    out.environments = combine_opt_vec(environments, other.environments);
    out.required_environments = combine_opt_vec(required_environments, other.required_environments);
    out.default_groups = combine_opt_vec(default_groups, other.default_groups);
    out.no_sources = combine_opt_override(no_sources, other.no_sources);

    // Сборка и установка
    out.link_mode = combine_opt_override(link_mode, other.link_mode);
    out.compile_bytecode = combine_opt_override(compile_bytecode, other.compile_bytecode);
    out.no_binary = combine_opt_vec(no_binary, other.no_binary);
    out.no_build = combine_opt_vec(no_build, other.no_build);
    out.no_build_isolation = combine_opt_override(no_build_isolation, other.no_build_isolation);
    out.no_build_isolation_package = combine_opt_vec(no_build_isolation_package, other.no_build_isolation_package);
    out.reinstall = combine_opt_override(reinstall, other.reinstall);
    out.upgrade = combine_opt_override(upgrade, other.upgrade);
    out.config_settings = combine_opt_map_override(config_settings, other.config_settings);

    // Параллелизм
    out.concurrent_downloads = combine_opt_override(concurrent_downloads, other.concurrent_downloads);
    out.concurrent_builds = combine_opt_override(concurrent_builds, other.concurrent_builds);
    out.concurrent_installs = combine_opt_override(concurrent_installs, other.concurrent_installs);

    // Публикация и прочее
    out.publish_url = combine_opt_override(publish_url, other.publish_url);
    out.check_url = combine_opt_override(check_url, other.check_url);
    out.torch_backend = combine_opt_override(torch_backend, other.torch_backend);
    out.required_version = combine_opt_override(required_version, other.required_version);
    out.no_config = combine_opt_override(no_config, other.no_config);
    out.no_system_config = combine_opt_override(no_system_config, other.no_system_config);

    // Слияние вложенных групп опций
    out.pip = combine_opt(pip, other.pip, [](PipOptions a, const PipOptions& b) { return a.combine(b); });
    out.resolver = combine_opt(resolver, other.resolver, [](ResolverOptions a, const ResolverOptions& b) { return a.combine(b); });
    out.install = combine_opt(install, other.install, [](InstallOptions a, const InstallOptions& b) { return a.combine(b); });
    out.publish = combine_opt(publish, other.publish, [](PublishOptions a, const PublishOptions& b) { return a.combine(b); });
    out.python = combine_opt(python, other.python, [](PythonOptions a, const PythonOptions& b) { return a.combine(b); });
    out.cache = combine_opt(cache, other.cache, [](CacheOptions a, const CacheOptions& b) { return a.combine(b); });
    out.network = combine_opt(network, other.network, [](NetworkOptions a, const NetworkOptions& b) { return a.combine(b); });
    out.tls = tls.combine(other.tls);

    // Происхождение и предупреждения
    out.origin_path = !origin_path.empty() ? origin_path : other.origin_path;
    out.origin = !origin.empty() ? origin : other.origin;
    out.unknown_keys = combine_vec(unknown_keys, other.unknown_keys);
    return out;
}

} // namespace yv::settings
