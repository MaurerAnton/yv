#pragma once

// yv-audit-operations: общие операции аудита уязвимостей и отчётности (Text / JSON / SARIF).
// Порт upstream crates/uv-audit-operations (0.14.0) на C++20.
// Пространство имён: yv::audit_ops

#include "yv/audit.hpp"
#include "yv/cache.hpp"
#include "yv/command_support.hpp"
#include "yv/installer/site_packages.hpp"
#include "yv/lock.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace yv::audit_ops {

/// Параметры запуска аудита зависимостей.
struct AuditOptions {
    yv::audit::AuditOutputFormat output_format{yv::audit::AuditOutputFormat::Text};
    yv::audit::VulnerabilityServiceFormat service_format{yv::audit::VulnerabilityServiceFormat::Osv};
    std::optional<std::string> service_url;
    std::vector<yv::audit::VulnerabilityID> ignore;
    std::vector<yv::audit::VulnerabilityID> ignore_until_fixed;
    std::vector<std::string> extras;
    std::vector<std::string> groups;
    bool offline{false};
    bool use_cache{true};
    bool use_color{false};
    std::filesystem::path artifact_path{"uv.lock"};
    std::filesystem::path root_dir;
    /// Пользовательский провайдер PEP 792 статусов проектов (опционально).
    yv::audit::ProjectStatusAudit::Fetcher status_fetcher;
    /// Пользовательский HTTP-транспорт для OSV (удобно для модульных и офлайн-тестов).
    std::function<std::string(const std::string& method,
                              const std::string& url,
                              const std::optional<std::string>& body,
                              std::vector<std::string>& response_headers)>
        custom_transport;
};

/// Итог выполнения аудита.
struct AuditOutcome {
    std::size_t n_packages{0};
    yv::audit::Findings findings;
    std::unordered_set<yv::audit::VulnerabilityID> matched_ignores;
    std::vector<yv::audit::VulnerabilityID> unmatched_ignores;
    yv::audit::AuditReport report;
    yv::command_support::ExitStatus exit_status{yv::command_support::ExitStatus::Success};

    bool has_vulnerabilities() const noexcept {
        return findings.has_vulnerabilities();
    }
};

/// Преобразовать путь к артефакту (например, `uv.lock`) в нормализованный URI для SARIF.
std::string resolve_artifact_uri(const std::filesystem::path& path,
                                 const std::filesystem::path& root_dir = {});

/// Собрать список аудируемых зависимостей из `uv.lock` с учётом extras/groups.
std::vector<yv::audit::Dependency> collect_dependencies_from_lock(
    const yv::lock::Lock& lock,
    const std::vector<std::string>& extras = {},
    const std::vector<std::string>& groups = {});

/// Собрать список аудируемых зависимостей из установленных пакетов окружения (`SitePackages`).
std::vector<yv::audit::Dependency> collect_dependencies_from_site_packages(
    const yv::installer::SitePackages& site_packages);

/// Вывести предупреждения для правил `--ignore` / `--ignore-until-fixed`,
/// которые не совпали ни с одной найденной уязвимостью.
std::vector<yv::audit::VulnerabilityID> warn_unmatched_ignores(
    const std::vector<yv::audit::VulnerabilityID>& ignore,
    const std::vector<yv::audit::VulnerabilityID>& ignore_until_fixed,
    const std::unordered_set<yv::audit::VulnerabilityID>& matched_ignores,
    std::string_view scope = "the lockfile");

/// Выполнить аудит произвольного списка зависимостей через OSV (+ опциональный PEP 792 статус).
AuditOutcome audit_dependencies(
    const std::vector<yv::audit::Dependency>& dependencies,
    const AuditOptions& options,
    const yv::cache::Cache& cache);

/// Выполнить аудит lock-файла `uv.lock`.
AuditOutcome audit_lock(
    const yv::lock::Lock& lock,
    const AuditOptions& options,
    const yv::cache::Cache& cache);

/// Выполнить аудит установленных пакетов окружения (`SitePackages`).
AuditOutcome audit_site_packages(
    const yv::installer::SitePackages& site_packages,
    const AuditOptions& options,
    const yv::cache::Cache& cache);

/// Отрендерить результат аудита в указанные потоки с учётом `Printer` и формата вывода.
yv::command_support::ExitStatus render_audit_outcome(
    const AuditOutcome& outcome,
    const AuditOptions& options,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

} // namespace yv::audit_ops
