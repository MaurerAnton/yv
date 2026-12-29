// yv-settings/src/options_resolved.cpp: сборка итоговой структуры ResolvedSettings
// из объединённых Options (приоритет: CLI > env > filesystem).

#include "yv/settings/options.hpp"

namespace yv::settings {

namespace {

/// Выбрать первое заданное поле из цепочки (верхний уровень -> секция pip -> специальная секция).
template <typename T, typename Getter, typename... Getters>
std::optional<T> first_present(Getter&& first, Getters&&... rest) {
    auto val = first();
    if (val.has_value()) return val;
    if constexpr (sizeof...(rest) > 0) {
        return first_present<T>(std::forward<Getters>(rest)...);
    } else {
        return std::nullopt;
    }
}

} // namespace

ResolvedSettings ResolvedSettings::combine(const Options& cli_opts,
                                           const Options& env_opts,
                                           const Options& fs_opts) {
    // Приоритет: CLI > env > filesystem.
    const Options merged = cli_opts.combine(env_opts.combine(fs_opts));

    ResolvedSettings out;
    out.warnings = merged.unknown_keys;

    const auto& pip = merged.pip;
    const auto& res = merged.resolver;
    const auto& ins = merged.install;
    const auto& pub = merged.publish;
    const auto& py = merged.python;
    const auto& cache = merged.cache;
    const auto& net = merged.network;

    // Источники и индексы
    auto idx_url = first_present<std::string>(
        [&]() { return merged.index_url; },
        [&]() -> std::optional<std::string> { return pip ? pip->index_url : std::nullopt; });
    if (idx_url) out.index_url.push_back(*idx_url);

    auto extra = first_present<std::vector<std::string>>(
        [&]() { return merged.extra_index_url; },
        [&]() -> std::optional<std::vector<std::string>> { return pip ? pip->extra_index_url : std::nullopt; });
    if (extra) {
        out.extra_index_url = *extra;
        out.index_url.insert(out.index_url.end(), extra->begin(), extra->end());
    }
    auto idxs = first_present<std::vector<yv::workspace::Index>>(
        [&]() { return merged.index; },
        [&]() -> std::optional<std::vector<yv::workspace::Index>> { return pip ? pip->index : std::nullopt; });
    if (idxs) out.index = *idxs;

    out.default_index = first_present<yv::workspace::Index>(
        [&]() { return merged.default_index; },
        [&]() -> std::optional<yv::workspace::Index> { return pip ? pip->default_index : std::nullopt; });

    auto links = first_present<std::vector<std::string>>(
        [&]() { return merged.find_links; },
        [&]() -> std::optional<std::vector<std::string>> { return pip ? pip->find_links : std::nullopt; });
    if (links) out.find_links = *links;

    out.no_index = first_present<bool>(
        [&]() { return merged.no_index; },
        [&]() -> std::optional<bool> { return pip ? pip->no_index : std::nullopt; }).value_or(false);

    // Стратегии и аутентификация
    auto idx_str = first_present<std::string>(
        [&]() { return merged.index_strategy; },
        [&]() -> std::optional<std::string> { return pip ? pip->index_strategy : std::nullopt; },
        [&]() -> std::optional<std::string> { return res ? res->index_strategy : std::nullopt; });
    if (idx_str) {
        if (auto p = parse_index_strategy(*idx_str)) out.index_strategy = *p;
        else out.warnings.push_back("Invalid index-strategy value: `" + *idx_str + "`");
    }

    auto kp = first_present<std::string>(
        [&]() { return merged.keyring_provider; },
        [&]() -> std::optional<std::string> { return pip ? pip->keyring_provider : std::nullopt; },
        [&]() -> std::optional<std::string> { return res ? res->keyring_provider : std::nullopt; });
    if (kp) {
        if (auto p = parse_keyring_provider(*kp)) out.keyring_provider = *p;
        else out.warnings.push_back("Invalid keyring-provider value: `" + *kp + "`");
    }

    auto insecure = first_present<std::vector<std::string>>(
        [&]() { return merged.allow_insecure_host; },
        [&]() -> std::optional<std::vector<std::string>> { return pip ? pip->allow_insecure_host : std::nullopt; },
        [&]() -> std::optional<std::vector<std::string>> { return net ? net->allow_insecure_host : std::nullopt; });
    if (insecure) out.allow_insecure_host = *insecure;

    // Сеть и кэш
    out.native_tls = first_present<bool>(
        [&]() { return merged.native_tls; },
        [&]() -> std::optional<bool> { return pip ? pip->native_tls : std::nullopt; },
        [&]() -> std::optional<bool> { return net ? net->native_tls : std::nullopt; }).value_or(false);
    out.offline = first_present<bool>(
        [&]() { return merged.offline; },
        [&]() -> std::optional<bool> { return pip ? pip->offline : std::nullopt; }).value_or(false);
    out.no_cache = first_present<bool>(
        [&]() { return merged.no_cache; },
        [&]() -> std::optional<bool> { return pip ? pip->no_cache : std::nullopt; },
        [&]() -> std::optional<bool> { return cache ? cache->no_cache : std::nullopt; }).value_or(false);
    out.cache_dir = first_present<std::string>(
        [&]() { return merged.cache_dir; },
        [&]() -> std::optional<std::string> { return pip ? pip->cache_dir : std::nullopt; },
        [&]() -> std::optional<std::string> { return cache ? cache->cache_dir : std::nullopt; });

    // Preview и Python
    out.preview = first_present<bool>(
        [&]() { return merged.preview; },
        [&]() -> std::optional<bool> { return pip ? pip->preview : std::nullopt; }).value_or(false)
        ? yv::configuration::PreviewMode::Enabled : yv::configuration::PreviewMode::Disabled;

    auto py_pref = first_present<std::string>(
        [&]() { return merged.python_preference; },
        [&]() -> std::optional<std::string> { return pip ? pip->python_preference : std::nullopt; },
        [&]() -> std::optional<std::string> { return py ? py->python_preference : std::nullopt; });
    if (py_pref) {
        if (auto p = parse_python_preference(*py_pref)) out.python_preference = *p;
        else out.warnings.push_back("Invalid python-preference value: `" + *py_pref + "`");
    }
    out.python_downloads = first_present<std::string>(
        [&]() { return merged.python_downloads; },
        [&]() -> std::optional<std::string> { return pip ? pip->python_downloads : std::nullopt; },
        [&]() -> std::optional<std::string> { return py ? py->python_downloads : std::nullopt; });
    out.managed_python = first_present<bool>(
        [&]() { return merged.managed_python; },
        [&]() -> std::optional<bool> { return pip ? pip->managed_python : std::nullopt; },
        [&]() -> std::optional<bool> { return py ? py->managed_python : std::nullopt; }).value_or(false);
    out.no_managed_python = first_present<bool>(
        [&]() { return merged.no_managed_python; },
        [&]() -> std::optional<bool> { return pip ? pip->no_managed_python : std::nullopt; },
        [&]() -> std::optional<bool> { return py ? py->no_managed_python : std::nullopt; }).value_or(false);
    out.python_install_mirror = first_present<std::string>(
        [&]() { return merged.python_install_mirror; },
        [&]() -> std::optional<std::string> { return py ? py->python_install_mirror : std::nullopt; });
    out.pypy_install_mirror = first_present<std::string>(
        [&]() { return merged.pypy_install_mirror; },
        [&]() -> std::optional<std::string> { return py ? py->pypy_install_mirror : std::nullopt; });

    // Резолвинг
    auto resolution = first_present<std::string>(
        [&]() { return merged.resolution; },
        [&]() -> std::optional<std::string> { return pip ? pip->resolution : std::nullopt; },
        [&]() -> std::optional<std::string> { return res ? res->resolution : std::nullopt; });
    if (resolution) {
        if (auto p = parse_resolution_mode(*resolution)) out.resolution = *p;
        else out.warnings.push_back("Invalid resolution value: `" + *resolution + "`");
    }
    auto prerelease = first_present<std::string>(
        [&]() { return merged.prerelease; },
        [&]() -> std::optional<std::string> { return pip ? pip->prerelease : std::nullopt; },
        [&]() -> std::optional<std::string> { return res ? res->prerelease : std::nullopt; });
    if (prerelease) {
        if (auto p = parse_prerelease_mode(*prerelease)) out.prerelease = *p;
        else out.warnings.push_back("Invalid prerelease value: `" + *prerelease + "`");
    }
    auto fork = first_present<std::string>(
        [&]() { return merged.fork_strategy; },
        [&]() -> std::optional<std::string> { return pip ? pip->fork_strategy : std::nullopt; },
        [&]() -> std::optional<std::string> { return res ? res->fork_strategy : std::nullopt; });
    if (fork) {
        if (auto p = parse_fork_strategy(*fork)) out.fork_strategy = *p;
        else out.warnings.push_back("Invalid fork-strategy value: `" + *fork + "`");
    }
    out.exclude_newer = first_present<std::string>(
        [&]() { return merged.exclude_newer; },
        [&]() -> std::optional<std::string> { return pip ? pip->exclude_newer : std::nullopt; },
        [&]() -> std::optional<std::string> { return res ? res->exclude_newer : std::nullopt; });

    // Сборка и установка
    auto lm = first_present<std::string>(
        [&]() { return merged.link_mode; },
        [&]() -> std::optional<std::string> { return pip ? pip->link_mode : std::nullopt; },
        [&]() -> std::optional<std::string> { return ins ? ins->link_mode : std::nullopt; });
    if (lm) {
        if (auto p = parse_link_mode(*lm)) out.link_mode = *p;
        else out.warnings.push_back("Invalid link-mode value: `" + *lm + "`");
    }
    out.compile_bytecode = first_present<bool>(
        [&]() { return merged.compile_bytecode; },
        [&]() -> std::optional<bool> { return pip ? pip->compile_bytecode : std::nullopt; },
        [&]() -> std::optional<bool> { return ins ? ins->compile_bytecode : std::nullopt; }).value_or(false);

    auto nb = first_present<std::vector<yv::PackageName>>(
        [&]() { return merged.no_binary; },
        [&]() -> std::optional<std::vector<yv::PackageName>> { return pip ? pip->no_binary : std::nullopt; });
    if (nb) for (const auto& x : *nb) out.no_binary.push_back(x.raw());

    auto nbf = first_present<std::vector<yv::PackageName>>(
        [&]() { return merged.no_build; },
        [&]() -> std::optional<std::vector<yv::PackageName>> { return pip ? pip->no_build : std::nullopt; });
    if (nbf) for (const auto& x : *nbf) out.no_build.push_back(x.raw());

    out.no_build_isolation = first_present<bool>(
        [&]() { return merged.no_build_isolation; },
        [&]() -> std::optional<bool> { return pip ? pip->no_build_isolation : std::nullopt; },
        [&]() -> std::optional<bool> { return ins ? ins->no_build_isolation : std::nullopt; }).value_or(false);

    auto nbi_pkg = first_present<std::vector<yv::PackageName>>(
        [&]() { return merged.no_build_isolation_package; },
        [&]() -> std::optional<std::vector<yv::PackageName>> { return pip ? pip->no_build_isolation_package : std::nullopt; },
        [&]() -> std::optional<std::vector<yv::PackageName>> { return ins ? ins->no_build_isolation_package : std::nullopt; });
    if (nbi_pkg) out.no_build_isolation_package = *nbi_pkg;

    out.reinstall = first_present<bool>(
        [&]() { return merged.reinstall; },
        [&]() -> std::optional<bool> { return pip ? pip->reinstall : std::nullopt; },
        [&]() -> std::optional<bool> { return ins ? ins->reinstall : std::nullopt; }).value_or(false);
    out.upgrade = first_present<bool>(
        [&]() { return merged.upgrade; },
        [&]() -> std::optional<bool> { return pip ? pip->upgrade : std::nullopt; },
        [&]() -> std::optional<bool> { return ins ? ins->upgrade : std::nullopt; }).value_or(false);

    auto cfg = first_present<std::map<std::string, std::vector<std::string>>>(
        [&]() { return merged.config_settings; },
        [&]() -> std::optional<std::map<std::string, std::vector<std::string>>> { return pip ? pip->config_settings : std::nullopt; },
        [&]() -> std::optional<std::map<std::string, std::vector<std::string>>> { return ins ? ins->config_settings : std::nullopt; });
    if (cfg) out.config_settings = *cfg;

    // Параллелизм
    out.concurrent_downloads = first_present<std::uint32_t>(
        [&]() { return merged.concurrent_downloads; },
        [&]() -> std::optional<std::uint32_t> { return pip ? pip->concurrent_downloads : std::nullopt; },
        [&]() -> std::optional<std::uint32_t> { return net ? net->concurrent_downloads : std::nullopt; }).value_or(50u);
    out.concurrent_builds = first_present<std::uint32_t>(
        [&]() { return merged.concurrent_builds; },
        [&]() -> std::optional<std::uint32_t> { return pip ? pip->concurrent_builds : std::nullopt; },
        [&]() -> std::optional<std::uint32_t> { return net ? net->concurrent_builds : std::nullopt; }).value_or(4u);
    out.concurrent_installs = first_present<std::uint32_t>(
        [&]() { return merged.concurrent_installs; },
        [&]() -> std::optional<std::uint32_t> { return pip ? pip->concurrent_installs : std::nullopt; },
        [&]() -> std::optional<std::uint32_t> { return net ? net->concurrent_installs : std::nullopt; }).value_or(8u);

    // Публикация и прочие ключи
    out.publish_url = first_present<std::string>(
        [&]() { return merged.publish_url; },
        [&]() -> std::optional<std::string> { return pip ? pip->publish_url : std::nullopt; },
        [&]() -> std::optional<std::string> { return pub ? pub->publish_url : std::nullopt; });
    out.check_url = first_present<std::string>(
        [&]() { return merged.check_url; },
        [&]() -> std::optional<std::string> { return pip ? pip->check_url : std::nullopt; },
        [&]() -> std::optional<std::string> { return pub ? pub->check_url : std::nullopt; });
    out.torch_backend = first_present<std::string>(
        [&]() { return merged.torch_backend; },
        [&]() -> std::optional<std::string> { return pip ? pip->torch_backend : std::nullopt; },
        [&]() -> std::optional<std::string> { return res ? res->torch_backend : std::nullopt; });
    out.required_version = first_present<std::string>(
        [&]() { return merged.required_version; },
        [&]() -> std::optional<std::string> { return pip ? pip->required_version : std::nullopt; },
        [&]() -> std::optional<std::string> { return res ? res->required_version : std::nullopt; });

    auto excl_dep = first_present<std::vector<yv::PackageName>>(
        [&]() { return merged.exclude_dependencies; },
        [&]() -> std::optional<std::vector<yv::PackageName>> { return pip ? pip->exclude_dependencies : std::nullopt; },
        [&]() -> std::optional<std::vector<yv::PackageName>> { return res ? res->exclude_dependencies : std::nullopt; });
    if (excl_dep) out.exclude_dependencies = *excl_dep;

    auto ov_dep = first_present<std::vector<yv::Requirement>>(
        [&]() { return merged.override_dependencies; },
        [&]() -> std::optional<std::vector<yv::Requirement>> { return pip ? pip->override_dependencies : std::nullopt; },
        [&]() -> std::optional<std::vector<yv::Requirement>> { return res ? res->override_dependencies : std::nullopt; });
    if (ov_dep) out.override_dependencies = *ov_dep;

    auto con_dep = first_present<std::vector<yv::Requirement>>(
        [&]() { return merged.constraint_dependencies; },
        [&]() -> std::optional<std::vector<yv::Requirement>> { return pip ? pip->constraint_dependencies : std::nullopt; },
        [&]() -> std::optional<std::vector<yv::Requirement>> { return res ? res->constraint_dependencies : std::nullopt; });
    if (con_dep) out.constraint_dependencies = *con_dep;

    auto envs = first_present<std::vector<std::string>>(
        [&]() { return merged.environments; },
        [&]() -> std::optional<std::vector<std::string>> { return pip ? pip->environments : std::nullopt; },
        [&]() -> std::optional<std::vector<std::string>> { return res ? res->environments : std::nullopt; });
    if (envs) out.environments = *envs;

    auto req_envs = first_present<std::vector<std::string>>(
        [&]() { return merged.required_environments; },
        [&]() -> std::optional<std::vector<std::string>> { return pip ? pip->required_environments : std::nullopt; },
        [&]() -> std::optional<std::vector<std::string>> { return res ? res->required_environments : std::nullopt; });
    if (req_envs) out.required_environments = *req_envs;

    if (merged.default_groups) out.default_groups = *merged.default_groups;
    out.no_sources = first_present<bool>(
        [&]() { return merged.no_sources; },
        [&]() -> std::optional<bool> { return res ? res->no_sources : std::nullopt; }).value_or(false);

    return out;
}

} // namespace yv::settings
