// yv-audit-operations: реализация операций аудита lock-файлов и окружений.

#include "yv/audit_operations.hpp"

#include "yv/fs.hpp"
#include "yv/warnings.hpp"

#include <algorithm>
#include <ostream>
#include <queue>
#include <set>
#include <unordered_set>

namespace yv::audit_ops {

namespace {

/// Проверить, является ли пакет в lock-файле виртуальным/корневым без реальной версии.
bool is_auditable_lock_package(const yv::lock::Package& pkg) {
    if (pkg.name.empty() || pkg.version.empty()) return false;
    if (pkg.source.kind == yv::lock::Source::Kind::Virtual) return false;
    return true;
}

/// Найти корень git-репозитория вверх от заданного пути.
std::optional<std::filesystem::path> find_git_root(const std::filesystem::path& start) {
    std::error_code ec;
    std::filesystem::path cur = std::filesystem::is_directory(start, ec)
                                    ? start
                                    : start.parent_path();
    while (!cur.empty()) {
        if (std::filesystem::exists(cur / ".git", ec)) {
            return cur;
        }
        auto parent = cur.parent_path();
        if (parent == cur) break;
        cur = std::move(parent);
    }
    return std::nullopt;
}

} // namespace

std::string resolve_artifact_uri(const std::filesystem::path& path,
                                 const std::filesystem::path& root_dir) {
    std::error_code ec;
    std::filesystem::path rel = path;

    if (!root_dir.empty()) {
        auto r = std::filesystem::relative(path, root_dir, ec);
        if (!ec && !r.empty() && !r.generic_string().starts_with("..")) {
            rel = std::move(r);
        }
    } else if (auto git_root = find_git_root(path); git_root.has_value()) {
        auto r = std::filesystem::relative(path, *git_root, ec);
        if (!ec && !r.empty() && !r.generic_string().starts_with("..")) {
            rel = std::move(r);
        }
    } else {
        auto cwd = std::filesystem::current_path(ec);
        if (!ec) {
            auto r = std::filesystem::relative(path, cwd, ec);
            if (!ec && !r.empty() && !r.generic_string().starts_with("..")) {
                rel = std::move(r);
            }
        }
    }

    std::string uri = rel.generic_string();
    return uri.empty() ? "uv.lock" : uri;
}

std::vector<yv::audit::Dependency> collect_dependencies_from_lock(
    const yv::lock::Lock& lock,
    const std::vector<std::string>& extras,
    const std::vector<std::string>& groups) {
    // Если явно указаны extras или groups — обходим достижимый подграф от корней воркспейса.
    std::set<std::string> reachable_names;
    const bool filter_graph = !extras.empty() || !groups.empty();

    if (filter_graph) {
        std::queue<const yv::lock::Package*> queue;
        for (const auto& pkg : lock.packages) {
            if (pkg.source.kind == yv::lock::Source::Kind::Virtual ||
                pkg.source.kind == yv::lock::Source::Kind::Editable ||
                pkg.source.kind == yv::lock::Source::Kind::Directory) {
                queue.push(&pkg);
            }
        }

        // Если явных корневых пакетов не найдено — берём все пакеты.
        if (!queue.empty()) {
            std::unordered_set<std::string> visited;
            auto enqueue_deps = [&](const std::vector<yv::lock::Dependency>& deps) {
                for (const auto& dep : deps) {
                    auto norm = yv::PackageName::normalize(dep.name);
                    if (!visited.insert(norm).second) continue;
                    reachable_names.insert(norm);
                    for (const auto* candidate : lock.packages_by_name(dep.name)) {
                        if (!dep.version.has_value() || candidate->version == *dep.version) {
                            queue.push(candidate);
                        }
                    }
                }
            };

            while (!queue.empty()) {
                const auto* cur = queue.front();
                queue.pop();
                auto norm_cur = yv::PackageName::normalize(cur->name);
                reachable_names.insert(norm_cur);
                enqueue_deps(cur->dependencies);
                for (const auto& ex : extras) {
                    if (auto it = cur->optional_dependencies.find(ex);
                        it != cur->optional_dependencies.end()) {
                        enqueue_deps(it->second);
                    }
                }
                for (const auto& grp : groups) {
                    if (auto it = cur->dev_dependencies.find(grp);
                        it != cur->dev_dependencies.end()) {
                        enqueue_deps(it->second);
                    }
                }
            }
        }
    }

    std::vector<yv::audit::Dependency> result;
    std::set<std::pair<std::string, std::string>> seen;
    for (const auto& pkg : lock.packages) {
        if (!is_auditable_lock_package(pkg)) continue;
        std::string norm = yv::PackageName::normalize(pkg.name);
        if (filter_graph && !reachable_names.empty() && !reachable_names.contains(norm)) {
            continue;
        }
        if (!seen.emplace(norm, pkg.version).second) continue;
        try {
            result.push_back(yv::audit::Dependency::parse(pkg.name, pkg.version));
        } catch (...) {
            // Пропускаем нестандартные версии локальных пакетов, не валидные для PEP 440.
        }
    }

    std::sort(result.begin(), result.end());
    return result;
}

std::vector<yv::audit::Dependency> collect_dependencies_from_site_packages(
    const yv::installer::SitePackages& site_packages) {
    std::vector<yv::audit::Dependency> result;
    std::set<std::pair<std::string, std::string>> seen;

    for (const auto& dist : site_packages.iter()) {
        std::string norm = yv::PackageName::normalize(dist.name());
        std::string ver = dist.version().to_string();
        if (norm.empty() || ver.empty()) continue;
        if (!seen.emplace(norm, ver).second) continue;
        result.emplace_back(yv::PackageName::parse(dist.name()), dist.version());
    }

    std::sort(result.begin(), result.end());
    return result;
}

std::vector<yv::audit::VulnerabilityID> warn_unmatched_ignores(
    const std::vector<yv::audit::VulnerabilityID>& ignore,
    const std::vector<yv::audit::VulnerabilityID>& ignore_until_fixed,
    const std::unordered_set<yv::audit::VulnerabilityID>& matched_ignores,
    std::string_view scope) {
    std::vector<yv::audit::VulnerabilityID> unmatched;
    auto check_list = [&](const std::vector<yv::audit::VulnerabilityID>& list) {
        for (const auto& id : list) {
            if (!matched_ignores.contains(id)) {
                unmatched.push_back(id);
                yv::warn_user("Ignored vulnerability `" + id.as_str() +
                              "` does not match any vulnerability in " + std::string(scope));
            }
        }
    };
    check_list(ignore);
    check_list(ignore_until_fixed);
    return unmatched;
}

AuditOutcome audit_dependencies(
    const std::vector<yv::audit::Dependency>& dependencies,
    const AuditOptions& options,
    const yv::cache::Cache& cache) {
    AuditOutcome outcome;
    outcome.n_packages = dependencies.size();

    std::vector<yv::audit::Finding> raw_findings;

    // 1. Запрос к сервису уязвимостей (OSV.dev)
    if (!dependencies.empty()) {
        yv::audit::OsvClientOptions osv_opts;
        osv_opts.base_url = options.service_url;
        osv_opts.offline = options.offline;
        osv_opts.use_cache = options.use_cache;

        yv::audit::OsvService service = options.custom_transport
            ? yv::audit::OsvService(yv::cache::Cache::from_path(cache.root()),
                                    osv_opts,
                                    options.custom_transport)
            : yv::audit::OsvService(yv::cache::Cache::from_path(cache.root()), osv_opts);

        auto osv_findings = service.query_batch(dependencies, yv::audit::OsvFilter::All);
        raw_findings.insert(raw_findings.end(),
                            std::make_move_iterator(osv_findings.begin()),
                            std::make_move_iterator(osv_findings.end()));
    }

    // 2. Опциональный аудит неблагоприятных статусов проектов (PEP 792)
    if (options.status_fetcher && !dependencies.empty()) {
        std::vector<yv::PackageName> unique_names;
        std::set<std::string> seen;
        for (const auto& dep : dependencies) {
            if (seen.insert(dep.name().normalized()).second) {
                unique_names.push_back(dep.name());
            }
        }
        yv::audit::ProjectStatusAudit status_audit(options.status_fetcher);
        auto status_findings = status_audit.query_batch(unique_names);
        for (const auto& f : status_findings.items()) {
            raw_findings.push_back(f);
        }
    }

    // 3. Применение правил --ignore и --ignore-until-fixed (паритет с uv-audit-operations/src/lib.rs)
    std::vector<yv::audit::Finding> filtered;
    for (auto& finding : raw_findings) {
        if (finding.is_vulnerability()) {
            const auto& vuln = finding.as_vulnerability();
            bool ignored = false;

            for (const auto& rule_id : options.ignore) {
                if (vuln.matches(rule_id)) {
                    outcome.matched_ignores.insert(rule_id);
                    ignored = true;
                }
            }
            for (const auto& rule_id : options.ignore_until_fixed) {
                if (vuln.matches(rule_id)) {
                    outcome.matched_ignores.insert(rule_id);
                    if (vuln.fix_versions.empty()) {
                        ignored = true;
                    }
                }
            }

            if (!ignored) {
                filtered.push_back(std::move(finding));
            }
        } else {
            filtered.push_back(std::move(finding));
        }
    }

    outcome.findings = yv::audit::Findings(std::move(filtered));
    outcome.unmatched_ignores = warn_unmatched_ignores(
        options.ignore, options.ignore_until_fixed, outcome.matched_ignores, "the audited packages");

    outcome.report.n_packages = outcome.n_packages;
    outcome.report.findings = outcome.findings;
    outcome.report.matched_ignores = outcome.matched_ignores;
    outcome.report.artifact_uri = resolve_artifact_uri(options.artifact_path, options.root_dir);

    outcome.exit_status = outcome.findings.has_vulnerabilities()
        ? yv::command_support::ExitStatus::Failure
        : yv::command_support::ExitStatus::Success;

    return outcome;
}

AuditOutcome audit_lock(
    const yv::lock::Lock& lock,
    const AuditOptions& options,
    const yv::cache::Cache& cache) {
    auto deps = collect_dependencies_from_lock(lock, options.extras, options.groups);
    return audit_dependencies(deps, options, cache);
}

AuditOutcome audit_site_packages(
    const yv::installer::SitePackages& site_packages,
    const AuditOptions& options,
    const yv::cache::Cache& cache) {
    auto deps = collect_dependencies_from_site_packages(site_packages);
    return audit_dependencies(deps, options, cache);
}

yv::command_support::ExitStatus render_audit_outcome(
    const AuditOutcome& outcome,
    const AuditOptions& options,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    const std::string rendered = outcome.report.render(options.output_format, options.use_color);
    if (options.output_format == yv::audit::AuditOutputFormat::Text) {
        printer.write_stdout_important(rendered, out);
        if (!rendered.empty() && rendered.back() != '\n') {
            printer.write_stdout_important("\n", out);
        }
    } else {
        printer.write_json(rendered, out);
        if (!rendered.empty() && rendered.back() != '\n') {
            printer.write_json("\n", out);
        }
    }
    (void)err;
    return outcome.exit_status;
}

} // namespace yv::audit_ops
