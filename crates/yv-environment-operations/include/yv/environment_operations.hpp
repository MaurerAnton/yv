#pragma once

// yv-environment-operations: управление виртуальными окружениями проекта,
// PEP 723 скриптов и эфемерных `--with` окружений, целевая синхронизация
// (`InstallTarget`, `sync_environment`) и проверка на вредоносные пакеты (OSV Malware).
// Порт upstream crates/uv-environment-operations (0.14.0) на C++20.
// Пространство имён: yv::env_ops

#include "yv/audit.hpp"
#include "yv/cache.hpp"
#include "yv/command_support.hpp"
#include "yv/configuration.hpp"
#include "yv/distribution/database.hpp"
#include "yv/distribution_types.hpp"
#include "yv/install_operations.hpp"
#include "yv/install_wheel.hpp"
#include "yv/installer.hpp"
#include "yv/lock.hpp"
#include "yv/lock_operations.hpp"
#include "yv/python_discovery.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/resolve_operations.hpp"
#include "yv/scripts.hpp"
#include "yv/virtualenv.hpp"
#include "yv/workspace.hpp"

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace yv::env_ops {

/// Ошибка операций над виртуальным окружением.
class EnvironmentError : public std::runtime_error {
public:
    enum class Kind : std::uint8_t {
        InterpreterNotFound,
        IncompatiblePython,
        VenvCreationFailed,
        SyncFailed,
        MalwareDetected,
        Io,
    };

    Kind kind{Kind::VenvCreationFailed};
    std::string detail;

    EnvironmentError(Kind k, std::string msg, std::string det = {})
        : std::runtime_error(std::move(msg)), kind(k), detail(std::move(det)) {}
};

/// Обёртка над живым окружением Python (корень venv, интерпретатор, `Layout`, `SitePackages`).
struct PythonEnvironment {
    std::filesystem::path root;
    yv::python::Interpreter interpreter;
    yv::install::Layout layout;

    /// Открыть существующее виртуальное окружение (`.venv` / системный интерпретатор).
    static PythonEnvironment from_root(const std::filesystem::path& venv_root);

    /// Создать (или переиспользовать совместимое) виртуальное окружение по заданному пути.
    static PythonEnvironment create_or_reuse(
        const std::filesystem::path& venv_root,
        const yv::python::Interpreter& base_interpreter,
        const std::optional<std::string>& requires_python = std::nullopt,
        const yv::virtualenv::Prompt& prompt = yv::virtualenv::Prompt::none(),
        bool clear = false,
        bool system_site_packages = false,
        bool relocatable = false);

    /// Построить `SitePackages` для текущего окружения.
    yv::installer::SitePackages site_packages() const;

    /// Построить `yv::install::Layout` из `Interpreter`.
    static yv::install::Layout layout_from_interpreter(const yv::python::Interpreter& interp);
};

/// Определение проектного окружения (`.venv` / `UV_PROJECT_ENVIRONMENT` / `--active`).
struct ProjectEnvironmentOptions {
    std::optional<std::filesystem::path> explicit_path;
    bool active{false};
    bool clear{false};
    bool system_site_packages{false};
    bool relocatable{false};
};

/// Найти или создать виртуальное окружение проекта (`ProjectEnvironment`).
PythonEnvironment get_or_init_project_environment(
    const yv::workspace::Workspace& workspace,
    const yv::python::Interpreter& base_interpreter,
    const ProjectEnvironmentOptions& options = {});

/// Найти или создать кэшированное виртуальное окружение для PEP 723 скрипта (`ScriptEnvironment`).
PythonEnvironment get_or_init_script_environment(
    const yv::scripts::Pep723Script& script,
    const yv::python::Interpreter& base_interpreter,
    const yv::cache::Cache& cache,
    bool clear = false);

/// Найти или создать кэшированное эфемерное окружение для `--with` / `yvx` (`EphemeralEnvironment`).
PythonEnvironment get_or_init_ephemeral_environment(
    const std::vector<std::string>& with_requirements,
    const yv::python::Interpreter& base_interpreter,
    const yv::cache::Cache& cache,
    bool clear = false);

/// Спецификация цели установки для `sync_environment` (паритет с `InstallTarget`).
struct InstallTargetSpec {
    std::vector<std::string> extras;
    bool all_extras{false};
    std::vector<std::string> groups;
    std::vector<std::string> only_groups;
    std::vector<std::string> no_groups;
    bool dev{true};
    bool only_dev{false};
    bool all_groups{false};
    bool no_install_project{false};
    bool no_install_workspace{false};
    std::set<std::string> no_install_packages;
    std::vector<std::string> root_packages;

    /// Вычислить итоговый список активных extras для lock-файла/воркспейса.
    std::vector<std::string> resolved_extras(const yv::lock::Lock& lock) const;

    /// Вычислить итоговый список активных dependency-groups (с учётом `--no-dev`/`--all-groups`).
    std::vector<std::string> resolved_groups(const yv::lock::Lock& lock) const;
};

/// Опции синхронизации окружения из `uv.lock`.
struct SyncOptions {
    InstallTargetSpec target;
    std::optional<std::filesystem::path> install_root;
    yv::install_ops::Modifications modifications{yv::install_ops::Modifications::Exact};
    yv::configuration::Reinstall reinstall{yv::configuration::Reinstall::none()};
    yv::configuration::BuildOptions build_options;
    yv::install::LinkMode link_mode{yv::install::LinkMode::Clone};
    yv::types::HashStrategy hash_strategy{yv::types::HashStrategy::None};
    bool compile_bytecode{false};
    bool dry_run{false};
    bool check_malware{false};
    bool offline{false};
    std::size_t concurrency{0};
};

/// Проверить разрешённые пакеты на известное вредоносное ПО (`MAL-*`) через OSV.
std::vector<yv::audit::Vulnerability> check_malware(
    const yv::dist::Resolution& resolution,
    const yv::cache::Cache& cache,
    bool offline = false,
    const std::optional<std::string>& service_url = std::nullopt);

/// Синхронизировать окружение `env` с универсальным lock-файлом `lock`.
yv::install_ops::InstallOutcome sync_environment(
    const yv::lock::Lock& lock,
    const PythonEnvironment& env,
    const SyncOptions& options,
    yv::dist::DistributionDatabase& db,
    const yv::cache::Cache& cache,
    const yv::command_support::Printer& printer,
    std::ostream& err);

} // namespace yv::env_ops
