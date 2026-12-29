// yv-install-operations: реализация планирования, подготовки, установки и отчётности.

#include "yv/install_operations.hpp"

#include "yv/fs.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <map>
#include <ostream>
#include <sstream>

namespace yv::install_ops {

namespace fs = std::filesystem;

std::size_t Changelog::added_count() const noexcept {
    std::size_t n = 0;
    for (const auto& c : changes) {
        if (c.kind == PackageChange::Kind::Added || c.kind == PackageChange::Kind::Upgraded) ++n;
    }
    return n;
}

std::size_t Changelog::removed_count() const noexcept {
    std::size_t n = 0;
    for (const auto& c : changes) {
        if (c.kind == PackageChange::Kind::Removed) ++n;
    }
    return n;
}

std::size_t Changelog::reinstalled_count() const noexcept {
    std::size_t n = 0;
    for (const auto& c : changes) {
        if (c.kind == PackageChange::Kind::Reinstalled) ++n;
    }
    return n;
}

Changelog Changelog::from_plan(const yv::installer::Plan& plan) {
    Changelog log;
    std::map<std::string, std::string> removed_versions;
    for (const auto& inst : plan.reinstalls) {
        removed_versions[yv::PackageName::normalize(inst.name())] = inst.version().to_string();
    }

    // Удаляемые лишние пакеты (extraneous).
    for (const auto& ext : plan.extraneous) {
        PackageChange ch;
        ch.kind = PackageChange::Kind::Removed;
        ch.name = ext.name();
        ch.version = ext.version().to_string();
        log.changes.push_back(std::move(ch));
    }

    auto record_installed = [&](const std::string& name, const std::string& ver) {
        const std::string norm = yv::PackageName::normalize(name);
        auto it = removed_versions.find(norm);
        if (it != removed_versions.end()) {
            PackageChange ch;
            if (it->second == ver) {
                ch.kind = PackageChange::Kind::Reinstalled;
            } else {
                ch.kind = PackageChange::Kind::Upgraded;
                ch.previous_version = it->second;
            }
            ch.name = name;
            ch.version = ver;
            log.changes.push_back(std::move(ch));
            removed_versions.erase(it);
        } else {
            PackageChange ch;
            ch.kind = PackageChange::Kind::Added;
            ch.name = name;
            ch.version = ver;
            log.changes.push_back(std::move(ch));
        }
    };

    for (const auto& c : plan.cached) {
        record_installed(c.name(), c.version().to_string());
    }
    for (const auto& r : plan.remote) {
        record_installed(r.name().value_or(""),
                         r.version().has_value() ? r.version()->to_string() : "0");
    }

    // Оставшиеся reinstalls, не заменённые новой установкой.
    for (const auto& [norm, ver] : removed_versions) {
        PackageChange ch;
        ch.kind = PackageChange::Kind::Removed;
        ch.name = norm;
        ch.version = ver;
        log.changes.push_back(std::move(ch));
    }

    std::sort(log.changes.begin(), log.changes.end(),
              [](const PackageChange& a, const PackageChange& b) {
                  if (a.name != b.name) return a.name < b.name;
                  return a.version < b.version;
              });
    return log;
}

void log_changelog(const Changelog& changelog,
                   bool dry_run,
                   const yv::command_support::Printer& printer,
                   std::ostream& err) {
    if (changelog.empty()) return;
    if (dry_run) {
        printer.write_stderr("Would make the following changes:\n", err);
    }
    for (const auto& ch : changelog.changes) {
        switch (ch.kind) {
            case PackageChange::Kind::Added:
                printer.print_package_added(ch.name, ch.version, err);
                break;
            case PackageChange::Kind::Removed:
                printer.print_package_removed(ch.name, ch.version, err);
                break;
            case PackageChange::Kind::Reinstalled:
                printer.print_package_reinstalled(ch.name, ch.version, err);
                break;
            case PackageChange::Kind::Upgraded:
                printer.write_stderr(
                    printer.format_package_upgraded(
                        ch.name, ch.previous_version.value_or(""), ch.version) + "\n",
                    err);
                break;
        }
    }
}

std::string format_install_report_json(const InstallOutcome& outcome) {
    nlohmann::json root;
    root["version"] = "1";
    root["dry_run"] = outcome.dry_run;
    root["installed_count"] = outcome.report.installed_count;
    root["uninstalled_count"] = outcome.report.uninstalled_count;

    nlohmann::json items = nlohmann::json::array();
    for (const auto& ch : outcome.changelog.changes) {
        nlohmann::json entry;
        entry["name"] = ch.name;
        entry["version"] = ch.version;
        switch (ch.kind) {
            case PackageChange::Kind::Added:
                entry["action"] = "install";
                break;
            case PackageChange::Kind::Removed:
                entry["action"] = "uninstall";
                break;
            case PackageChange::Kind::Reinstalled:
                entry["action"] = "reinstall";
                break;
            case PackageChange::Kind::Upgraded:
                entry["action"] = "upgrade";
                if (ch.previous_version.has_value()) {
                    entry["previous_version"] = *ch.previous_version;
                }
                break;
        }
        items.push_back(std::move(entry));
    }
    root["install"] = std::move(items);
    return root.dump(2);
}

InstallOutcome install(
    const InstallRequest& request,
    yv::dist::DistributionDatabase& db,
    const yv::installer::SitePackages& site_packages,
    const yv::install::Layout& layout,
    const yv::cache::Cache& cache,
    const yv::command_support::Printer& printer,
    std::ostream& err) {
    InstallOutcome outcome;
    outcome.dry_run = request.dry_run;

    // 1. Построение минимального диффа установки через Planner::build.
    yv::installer::Plan plan = yv::installer::Planner::build(
        request.resolution,
        site_packages,
        request.reinstall,
        request.build_options,
        &cache,
        request.hash_strategy);

    if (request.modifications == Modifications::Sufficient) {
        plan.extraneous.clear();
    }

    outcome.changelog = Changelog::from_plan(plan);

    if (plan.no_changes()) {
        outcome.plan = std::move(plan);
        printer.print_audited(request.resolution.size(), err);
        return outcome;
    }

    // 2. В режиме `--dry-run` только выводим планируемый дифф без записи на диск.
    if (request.dry_run) {
        outcome.plan = std::move(plan);
        log_changelog(outcome.changelog, true, printer, err);
        if (request.report_path.has_value()) {
            yv::fs_util::write_atomic(*request.report_path, format_install_report_json(outcome));
        }
        return outcome;
    }

    // 3. Подготовка (скачивание и сборка) всех `plan.remote` через DistributionDatabase.
    const auto prep_start = std::chrono::steady_clock::now();
    if (!plan.remote.empty()) {
        std::vector<std::pair<yv::dist::Dist, std::string>> batch;
        batch.reserve(plan.remote.size());
        for (const auto& dist : plan.remote) {
            batch.emplace_back(dist, dist.name().value_or(""));
        }

        const yv::dist::HashPolicy hp = yv::types::hash_strategy_requires_hashes(request.hash_strategy)
                                            ? yv::dist::HashPolicy::Require
                                            : yv::dist::HashPolicy::None;

        auto prepared = db.get_or_build_wheels_batch(batch, hp, request.concurrency);
        for (std::size_t i = 0; i < prepared.size(); ++i) {
            auto& [pkg_name, res] = prepared[i];
            if (auto* dist_err = std::get_if<yv::dist::DistError>(&res)) {
                throw InstallOpError(
                    InstallOpError::Kind::Prepare,
                    "Failed to download or build `" + pkg_name + "`: " + dist_err->what());
            }
            const auto& local = std::get<yv::dist::LocalWheel>(res);
            std::error_code ec;
            fs::path wheel_path = (!local.target.empty() && fs::exists(local.target, ec))
                                      ? local.target
                                      : local.wheel_file.value_or(local.target);
            yv::Version ver = local.version().value_or(
                batch[i].first.version().value_or(yv::Version({0})));

            if (batch[i].first.is_editable()) {
                std::string url_str;
                if (batch[i].first.is_source()) {
                    if (auto* dsd = std::get_if<yv::dist::DirectorySourceDist>(
                            &batch[i].first.as_source().inner())) {
                        url_str = dsd->url.empty() ? ("file://" + dsd->install_path) : dsd->url;
                    }
                }
                if (url_str.empty()) {
                    url_str = batch[i].first.cache_key();
                }
                plan.cached.push_back(yv::dist::CachedDist::direct_url(
                    pkg_name, ver, wheel_path, url_str, true, local.hashes, local.cache_info));
            } else {
                plan.cached.push_back(yv::dist::CachedDist::registry(
                    pkg_name, ver, wheel_path, local.hashes, local.cache_info));
            }
            ++outcome.prepared_count;
        }
        plan.remote.clear();
        printer.print_prepared(outcome.prepared_count, err);
    }
    const auto prep_end = std::chrono::steady_clock::now();
    outcome.prepare_duration =
        std::chrono::duration_cast<std::chrono::milliseconds>(prep_end - prep_start);

    // 4. Выполнение плана установщиком (удаление extraneous/reinstalls + параллельная установка).
    const auto inst_start = std::chrono::steady_clock::now();
    yv::installer::InstallConfig inst_cfg;
    inst_cfg.link_mode = request.link_mode;
    inst_cfg.generate_scripts = request.generate_scripts;
    inst_cfg.compile_bytecode = false; // компиляцию запускаем контролируемо шагом 5
    inst_cfg.installer_name = request.installer_name;
    inst_cfg.num_threads = request.concurrency;

    yv::installer::Installer installer(layout, inst_cfg);
    outcome.report = installer.execute(plan);
    const auto inst_end = std::chrono::steady_clock::now();
    outcome.install_duration =
        std::chrono::duration_cast<std::chrono::milliseconds>(inst_end - inst_start);

    if (!outcome.report.ok()) {
        std::ostringstream oss;
        oss << "Installation failed:";
        for (const auto& e : outcome.report.errors) {
            oss << " " << e << ";";
        }
        throw InstallOpError(InstallOpError::Kind::Install, oss.str());
    }

    // 5. Опциональная компиляция .pyc байткода (`--compile-bytecode`).
    if (request.compile_bytecode && !layout.sys_executable.empty() && !layout.scheme.purelib.empty()) {
        auto comp = yv::installer::compile_tree(layout.sys_executable, layout.scheme.purelib);
        outcome.bytecode_result = comp;
    }

    // 6. Вывод статуса и диффа изменений.
    if (outcome.report.uninstalled_count > 0) {
        printer.print_uninstalled(outcome.report.uninstalled_count, err);
    }
    if (outcome.report.installed_count > 0) {
        printer.print_installed(outcome.report.installed_count, err);
    }
    log_changelog(outcome.changelog, false, printer, err);

    outcome.plan = std::move(plan);

    // 7. Опциональный JSON-отчёт (`--report`).
    if (request.report_path.has_value()) {
        yv::fs_util::write_atomic(*request.report_path, format_install_report_json(outcome));
    }

    return outcome;
}

} // namespace yv::install_ops
