#pragma once

// yv-install-operations: планирование, загрузка/сборка, установка, компиляция байткода,
// вывод диффа изменений и JSON-отчёт установки (--report / --dry-run).
// Порт upstream crates/uv-install-operations (0.14.0) на C++20.
// Пространство имён: yv::install_ops

#include "yv/cache.hpp"
#include "yv/command_support.hpp"
#include "yv/configuration.hpp"
#include "yv/dispatch.hpp"
#include "yv/distribution/database.hpp"
#include "yv/distribution_types.hpp"
#include "yv/install_wheel.hpp"
#include "yv/installer.hpp"
#include "yv/types.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace yv::install_ops {

/// Ошибка операции установки.
class InstallOpError : public std::runtime_error {
public:
    enum class Kind : std::uint8_t {
        Plan,
        Prepare,
        Uninstall,
        Install,
        BytecodeCompile,
        Io,
    };

    Kind kind{Kind::Install};
    std::string detail;

    InstallOpError(Kind k, std::string msg, std::string det = {})
        : std::runtime_error(std::move(msg)), kind(k), detail(std::move(det)) {}
};

/// Запись об изменении одного пакета при установке/синхронизации.
struct PackageChange {
    enum class Kind : std::uint8_t {
        Added,
        Removed,
        Reinstalled,
        Upgraded,
    };

    Kind kind{Kind::Added};
    std::string name;
    std::string version;
    std::optional<std::string> previous_version;
};

/// Сводный журнал изменений окружения (паритет с `Changelog` в `loggers.rs`).
struct Changelog {
    std::vector<PackageChange> changes;

    bool empty() const noexcept { return changes.empty(); }
    std::size_t added_count() const noexcept;
    std::size_t removed_count() const noexcept;
    std::size_t reinstalled_count() const noexcept;

    /// Построить `Changelog` по списку удалённых и установленных пакетов.
    static Changelog from_plan(const yv::installer::Plan& plan);
};

/// Режим модификации окружения (аналог `Modifications::Exact` vs `Modifications::Sufficient`).
enum class Modifications : std::uint8_t {
    /// Удалить лишние пакеты, не входящие в целевое разрешение (`sync`).
    Exact,
    /// Сохранить существующие неконфликтующие пакеты (`pip install`).
    Sufficient,
};

/// Параметры операции установки.
struct InstallRequest {
    yv::dist::Resolution resolution;
    Modifications modifications{Modifications::Sufficient};
    yv::configuration::Reinstall reinstall{yv::configuration::Reinstall::none()};
    yv::configuration::BuildOptions build_options;
    yv::install::LinkMode link_mode{yv::install::LinkMode::Clone};
    yv::types::HashStrategy hash_strategy{yv::types::HashStrategy::None};
    bool compile_bytecode{false};
    bool dry_run{false};
    bool generate_scripts{true};
    std::string installer_name{"yv"};
    std::size_t concurrency{0};
    /// Необязательный путь для записи JSON-отчёта установки (`--report`).
    std::optional<std::filesystem::path> report_path;
};

/// Результат выполнения операции установки.
struct InstallOutcome {
    yv::installer::Plan plan;
    yv::installer::InstallReport report;
    Changelog changelog;
    std::optional<yv::installer::CompileResult> bytecode_result;
    std::size_t prepared_count{0};
    std::chrono::milliseconds prepare_duration{0};
    std::chrono::milliseconds install_duration{0};
    bool dry_run{false};

    bool no_changes() const noexcept { return changelog.empty() && plan.no_changes(); }
};

/// Выполнить полную операцию установки/синхронизации окружения:
/// `Planner::build` -> `DistributionDatabase::get_or_build_wheels_batch` ->
/// `Installer::execute` -> `compile_tree` -> вывод диффа через `Printer` -> JSON report.
InstallOutcome install(
    const InstallRequest& request,
    yv::dist::DistributionDatabase& db,
    const yv::installer::SitePackages& site_packages,
    const yv::install::Layout& layout,
    const yv::cache::Cache& cache,
    const yv::command_support::Printer& printer,
    std::ostream& err);

/// Сформировать JSON-отчёт установки (формат pip/uv `--report`).
std::string format_install_report_json(const InstallOutcome& outcome);

/// Вывести журнал изменений (`+ pkg==1.0`, `- pkg==0.9`, `~ pkg==1.0`) в поток.
void log_changelog(const Changelog& changelog,
                   bool dry_run,
                   const yv::command_support::Printer& printer,
                   std::ostream& err);

} // namespace yv::install_ops
