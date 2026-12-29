// yv-environment-operations: InstallTargetSpec, sync_environment и проверка на malware (OSV).

#include "yv/environment_operations.hpp"

#include <algorithm>
#include <ostream>
#include <set>

namespace yv::env_ops {

std::vector<std::string> InstallTargetSpec::resolved_extras(const yv::lock::Lock& lock) const {
    if (!all_extras) {
        return extras;
    }
    std::set<std::string> all;
    for (const auto& e : extras) all.insert(e);
    for (const auto& pkg : lock.packages) {
        if (!pkg.source.is_local()) continue;
        for (const auto& [ex, _] : pkg.optional_dependencies) {
            all.insert(ex);
        }
        if (pkg.metadata.has_value()) {
            for (const auto& ex : pkg.metadata->provides_extras) {
                all.insert(ex);
            }
        }
    }
    return {all.begin(), all.end()};
}

std::vector<std::string> InstallTargetSpec::resolved_groups(const yv::lock::Lock& lock) const {
    std::set<std::string> active;
    if (!only_groups.empty()) {
        for (const auto& g : only_groups) active.insert(g);
    } else if (only_dev) {
        active.insert("dev");
    } else {
        if (all_groups) {
            for (const auto& pkg : lock.packages) {
                if (!pkg.source.is_local()) continue;
                for (const auto& [grp, _] : pkg.dev_dependencies) {
                    active.insert(grp);
                }
            }
            for (const auto& [grp, _] : lock.manifest.dependency_groups) {
                active.insert(grp);
            }
        }
        if (dev) {
            active.insert("dev");
        }
        for (const auto& g : groups) {
            active.insert(g);
        }
    }
    for (const auto& ng : no_groups) {
        active.erase(ng);
    }
    return {active.begin(), active.end()};
}

std::vector<yv::audit::Vulnerability> check_malware(
    const yv::dist::Resolution& resolution,
    const yv::cache::Cache& cache,
    bool offline,
    const std::optional<std::string>& service_url) {
    std::vector<yv::audit::Dependency> deps;
    for (const auto& rdist : resolution.distributions()) {
        auto name = rdist.name();
        auto ver = rdist.version();
        if (!name.has_value() || name->empty() || !ver.has_value()) continue;
        try {
            deps.emplace_back(yv::PackageName::parse(*name), *ver);
        } catch (...) {
        }
    }
    if (deps.empty()) {
        return {};
    }

    yv::audit::OsvClientOptions opts;
    opts.base_url = service_url;
    opts.offline = offline;
    opts.use_cache = true;
    yv::audit::OsvService osv(yv::cache::Cache(cache.root()), opts);

    auto findings = osv.query_batch(deps, yv::audit::OsvFilter::Malware);
    std::vector<yv::audit::Vulnerability> malware;
    for (auto& f : findings) {
        if (f.is_vulnerability() && f.as_vulnerability().id.is_malware()) {
            malware.push_back(std::move(f.as_vulnerability()));
        }
    }
    return malware;
}

yv::install_ops::InstallOutcome sync_environment(
    const yv::lock::Lock& lock,
    const PythonEnvironment& env,
    const SyncOptions& options,
    yv::dist::DistributionDatabase& db,
    const yv::cache::Cache& cache,
    const yv::command_support::Printer& printer,
    std::ostream& err) {
    const auto active_extras = options.target.resolved_extras(lock);
    const auto active_groups = options.target.resolved_groups(lock);

    // 1. Преобразуем универсальный `uv.lock` в плоское разрешение для `env.interpreter.markers()`.
    yv::dist::Resolution raw_res = lock.to_resolution(
        env.interpreter.markers(),
        active_extras,
        active_groups,
        options.target.root_packages,
        options.install_root.value_or(std::filesystem::path{}));

    // 2. Применяем фильтры `--no-install-project`, `--no-install-workspace`, `--no-install-package`.
    yv::dist::Resolution filtered_res;
    std::set<std::string> workspace_names;
    for (const auto& m : lock.manifest.members) {
        workspace_names.insert(yv::PackageName::normalize(m));
    }
    std::set<std::string> root_locals;
    for (const auto& p : lock.packages) {
        if (p.source.is_local()) {
            root_locals.insert(yv::PackageName::normalize(p.name));
        }
    }
    std::set<std::string> skip_names;
    for (const auto& s : options.target.no_install_packages) {
        skip_names.insert(yv::PackageName::normalize(s));
    }

    for (const auto& rdist : raw_res.distributions()) {
        std::string nm = rdist.name().has_value() ? yv::PackageName::normalize(*rdist.name()) : "";
        if (!nm.empty()) {
            if (skip_names.contains(nm)) continue;
            if (options.target.no_install_workspace && workspace_names.contains(nm)) continue;
            if (options.target.no_install_project && root_locals.contains(nm)) continue;
        }
        if (rdist.is_installable()) {
            yv::dist::PackageId pid(
                rdist.name().value_or(""),
                rdist.version().has_value() ? rdist.version()->to_string() : "0");
            filtered_res.add_distribution(pid, rdist.as_installable());
        }
    }

    // 3. Опциональная проверка вредоносных пакетов перед установкой.
    if (options.check_malware) {
        auto malware = check_malware(filtered_res, cache, options.offline);
        if (!malware.empty()) {
            throw EnvironmentError(
                EnvironmentError::Kind::MalwareDetected,
                "Blocked installation of known malicious package `" +
                    malware.front().dependency.name().as_str() + "` (" +
                    malware.front().id.as_str() + ")");
        }
    }

    // 4. Запускаем установку/синхронизацию через `yv::install_ops::install`.
    yv::install_ops::InstallRequest ireq;
    ireq.resolution = std::move(filtered_res);
    ireq.modifications = options.modifications;
    ireq.reinstall = options.reinstall;
    ireq.build_options = options.build_options;
    ireq.link_mode = options.link_mode;
    ireq.hash_strategy = options.hash_strategy;
    ireq.compile_bytecode = options.compile_bytecode;
    ireq.dry_run = options.dry_run;
    ireq.concurrency = options.concurrency;

    auto site_packages = env.site_packages();
    return yv::install_ops::install(
        ireq, db, site_packages, env.layout, cache, printer, err);
}

} // namespace yv::env_ops
