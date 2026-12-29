#pragma once

// yv-lock-operations: высокоуровневые операции создания, валидации, сравнения
// и обновления универсального lock-файла `uv.lock` (для воркспейса и PEP 723 скриптов).
// Порт upstream crates/uv-lock-operations (0.14.0) на C++20.
// Пространство имён: yv::lock_ops

#include "yv/command_support.hpp"
#include "yv/configuration.hpp"
#include "yv/distribution/database.hpp"
#include "yv/distribution_types.hpp"
#include "yv/lock.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/resolve_operations.hpp"
#include "yv/scripts.hpp"
#include "yv/workspace.hpp"

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace yv::lock_ops {

/// Режим работы команды/операции блокировки (`uv lock` / `uv sync`).
enum class LockMode : std::uint8_t {
    Normal,  // Разрешить (с предпочтениями старого uv.lock) и записать uv.lock при изменениях
    Locked,  // Проверить актуальность существующего uv.lock; ошибка, если устарел или отсутствует
    Frozen,  // Использовать существующий uv.lock как есть без сетевых проверок и обновлений
    DryRun,  // Разрешить и показать дифф, не записывая файл на диск
    Check,   // Как Locked/DryRun: проверить, что uv.lock актуален (`uv lock --check`)
};

/// Ошибка операции блокировки.
class LockOpError : public std::runtime_error {
public:
    enum class Kind : std::uint8_t {
        MissingLockfile,
        OutOfDate,
        InvalidLockfile,
        NoWorkspaceOrScript,
        ResolutionFailed,
        Io,
    };

    Kind kind{Kind::OutOfDate};
    std::string detail;
    yv::Hints hints;

    LockOpError(Kind k, std::string msg, std::string det = {}, yv::Hints h = yv::Hints::none())
        : std::runtime_error(std::move(msg))
        , kind(k)
        , detail(std::move(det))
        , hints(std::move(h)) {}
};

/// Цель операции блокировки: воркспейс/проект или скрипт PEP 723.
struct LockTarget {
    enum class Kind : std::uint8_t {
        Workspace,
        Script,
    };

    Kind kind{Kind::Workspace};
    std::filesystem::path lock_path;
    std::filesystem::path root_dir;
    std::optional<yv::workspace::Workspace> workspace;
    std::optional<yv::scripts::Pep723Script> script;

    static LockTarget from_workspace(yv::workspace::Workspace ws);
    static LockTarget from_script(yv::scripts::Pep723Script script);

    /// Извлечь корневые требования для проверки `Lock::satisfies()`.
    std::vector<yv::lock::RootRequirement> root_requirements() const;

    /// Собрать плоский список требований и локальных пакетов для `ResolveRequest`.
    yv::resolver::Manifest build_manifest(const yv::resolver::Preferences& prefs = {}) const;

    /// Извлечь эффективный `requires-python` цели.
    std::optional<std::string> requires_python() const;

    /// Локальные пакеты цели (имя -> путь).
    std::map<std::string, std::filesystem::path> local_packages() const;
};

/// Запись об изменении одного пакета между старым и новым `uv.lock`.
struct LockDiffEntry {
    enum class Kind : std::uint8_t {
        Added,
        Removed,
        Updated,
    };

    Kind kind{Kind::Added};
    std::string name;
    std::string version;
    std::optional<std::string> previous_version;
};

/// Сравнение двух lock-файлов.
struct LockDiff {
    std::vector<LockDiffEntry> entries;

    bool empty() const noexcept { return entries.empty(); }
};

/// Запрос на выполнение операции блокировки.
struct LockRequest {
    LockMode mode{LockMode::Normal};
    yv::dist::IndexLocations index_locations;
    yv::resolver::ResolverOptions resolver_options;
    yv::configuration::BuildOptions build_options;
    std::optional<yv::python::Interpreter> interpreter;
    bool upgrade_all{false};
    std::set<yv::PackageName> upgrade_packages;
    bool offline{false};
};

/// Результат выполнения операции блокировки.
struct LockOutcome {
    yv::lock::Lock lock;
    LockDiff diff;
    bool updated{false};
    bool existed_before{false};
    std::filesystem::path lock_path;
};

/// Обнаружить цель блокировки (PEP 723 скрипт, если указан `script_path`, иначе воркспейс вверх от `cwd`).
LockTarget discover_lock_target(const std::filesystem::path& cwd,
                                const std::optional<std::filesystem::path>& script_path = std::nullopt);

/// Прочитать существующий `uv.lock` (возвращает `nullopt`, если файл отсутствует).
std::optional<yv::lock::Lock> read_existing_lock(const std::filesystem::path& lock_path);

/// Проверить, удовлетворяет ли `lock` всем корневым требованиям цели `target`.
bool validate_lock(const yv::lock::Lock& lock, const LockTarget& target);

/// Построить `yv::lock::Lock` v1 из результата разрешения (`ResolutionGraph` + `PopulatedCatalog`).
yv::lock::Lock build_lock_from_resolution(
    const yv::resolver::ResolutionGraph& graph,
    const yv::resolve_ops::PopulatedCatalog& catalog,
    const LockTarget& target,
    const LockRequest& request);

/// Вычислить дифф между предыдущим и новым lock-файлом.
LockDiff diff_locks(const std::optional<yv::lock::Lock>& old_lock,
                    const yv::lock::Lock& new_lock);

/// Вывести дифф lock-файла в поток `err`.
void print_lock_diff(const LockDiff& diff,
                     bool dry_run,
                     const yv::command_support::Printer& printer,
                     std::ostream& err);

/// Выполнить полную операцию блокировки (Normal / Locked / Frozen / DryRun / Check).
LockOutcome lock(
    const LockTarget& target,
    const LockRequest& request,
    yv::dist::DistributionDatabase& db,
    const yv::command_support::Printer& printer,
    std::ostream& err);

} // namespace yv::lock_ops
