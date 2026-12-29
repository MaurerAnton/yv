#pragma once

// yv-resolve-operations: высокоуровневые операции разрешения зависимостей, наполнения
// каталога версий из Simple API / локальных источников, `pip latest` и извлечения
// предпочтений из lock-файла.
// Порт upstream crates/uv-resolve-operations (0.14.0) на C++20.
// Пространство имён: yv::resolve_ops

#include "yv/command_support.hpp"
#include "yv/configuration.hpp"
#include "yv/dispatch.hpp"
#include "yv/distribution/database.hpp"
#include "yv/distribution_types.hpp"
#include "yv/lock.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/platform_tags.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/resolver.hpp"
#include "yv/resolver_types.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace yv::resolve_ops {

/// Ошибка операции разрешения зависимостей.
class ResolveOpError : public std::runtime_error {
public:
    enum class Kind : std::uint8_t {
        NoSolution,
        Network,
        InvalidRequirement,
        BuildFailure,
        MetadataUnavailable,
        Io,
    };

    Kind kind{Kind::NoSolution};
    std::string detail;
    yv::Hints hints;

    ResolveOpError(Kind k, std::string msg, std::string det = {}, yv::Hints h = yv::Hints::none())
        : std::runtime_error(std::move(msg))
        , kind(k)
        , detail(std::move(det))
        , hints(std::move(h)) {}
};

/// Дополнительные метаданные файлов релиза (сохраняются при наполнении каталога для lock-файла).
struct ReleaseArtifacts {
    std::optional<yv::dist::File> sdist;
    std::vector<yv::dist::File> wheels;
    std::optional<yv::dist::IndexUrl> index;
    std::optional<std::filesystem::path> local_path;
    bool editable{false};
};

/// Расширенный каталог с привязкой к артефактам (используется при построении `uv.lock`).
struct PopulatedCatalog {
    yv::resolver::PackageCatalog catalog;
    std::map<std::pair<std::string, std::string>, ReleaseArtifacts> artifacts;
    std::size_t packages_fetched{0};
    std::size_t metadata_fetches{0};
};

/// Запрос на разрешение зависимостей.
struct ResolveRequest {
    yv::resolver::Manifest manifest;
    yv::resolver::ResolverOptions resolver_options;
    yv::dist::IndexLocations index_locations;
    yv::configuration::BuildOptions build_options;
    std::optional<yv::python::Interpreter> interpreter;
    /// Явные локальные/воркспейс-пакеты (имя -> корневой каталог), добавляемые в каталог напрямую.
    std::map<std::string, std::filesystem::path> local_packages;
    /// Запрет сетевых запросов (использовать только кэш и локальные источники).
    bool offline{false};
    /// Максимум версий на пакет, для которых подгружаются метаданные при BFS-обходе.
    std::size_t max_versions_per_package{16};
};

/// Итог операции разрешения зависимостей.
struct ResolveOutcome {
    yv::resolver::ResolutionGraph graph;
    PopulatedCatalog catalog;
    std::chrono::milliseconds duration{0};
    std::size_t package_count{0};
};

/// Информация о последней версии пакета (`uv pip latest` / `resolve_latest`).
struct LatestVersionInfo {
    yv::PackageName name;
    std::optional<yv::Version> latest;
    std::optional<yv::Version> latest_prerelease;
    std::size_t total_versions{0};
    std::optional<std::string> error;
};

/// Наполнить `PopulatedCatalog` из `DistributionDatabase` (Simple API + локальные пакеты +
/// извлечение метаданных PEP 658 / wheel / sdist с учётом `exclude_newer`, `build_options`,
/// `tags`, `requires_python` и `preferences`).
PopulatedCatalog populate_catalog(
    const ResolveRequest& request,
    yv::dist::DistributionDatabase& db);

/// Выполнить полное разрешение зависимостей: наполнение каталога + `Resolver::resolve` +
/// вывод статуса `Resolved N packages in Xms` через `Printer`.
ResolveOutcome resolve(
    const ResolveRequest& request,
    yv::dist::DistributionDatabase& db,
    const yv::command_support::Printer& printer,
    std::ostream& err);

/// Извлечь `yv::resolver::Preferences` из существующего `uv.lock`,
/// исключая пакеты, помеченные к обновлению (`upgrade_packages` или `upgrade_all`).
yv::resolver::Preferences preferences_from_lock(
    const yv::lock::Lock& lock,
    bool upgrade_all = false,
    const std::set<yv::PackageName>& upgrade_packages = {});

/// Найти последние доступные версии указанных пакетов в заданных индексах.
std::vector<LatestVersionInfo> resolve_latest(
    const std::vector<yv::PackageName>& packages,
    const yv::dist::IndexLocations& index_locations,
    yv::dist::DistributionDatabase& db,
    bool include_prereleases = false,
    const std::optional<yv::dist::ExcludeNewer>& exclude_newer = std::nullopt);

/// Упростить маркеры требований с учётом известного диапазона `requires-python`.
yv::MarkerTree simplify_marker_for_python(
    const yv::MarkerTree& marker,
    const yv::dist::RequiresPython& requires_python);

} // namespace yv::resolve_ops
