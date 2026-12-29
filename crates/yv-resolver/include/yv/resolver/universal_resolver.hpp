#pragma once
// Универсальный и маркерно-ориентированный резолвер поверх PubGrubSolver (с поддержкой форков)

#include "yv/resolver/pubgrub_solver.hpp"
#include "yv/resolver_types.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace yv::resolver {

/// Условная зависимость с PEP 508 маркером для универсального/форкового разрешения.
struct MarkedDependency {
    PubGrubPackage package;
    yv::VersionRanges range;
    yv::MarkerTree marker{yv::MarkerTree::TRUE()};
    std::vector<yv::ExtraName> extras;
};

/// Версия пакета в каталоге универсального резолвера.
struct CatalogRelease {
    yv::Version version;
    std::vector<MarkedDependency> dependencies;
    bool yanked{false};
    std::string yanked_reason;
    yv::dist::RequiresPython requires_python;
    std::vector<std::string> hashes;
    std::optional<yv::dist::ExcludeNewer::TimePoint> upload_time;
    yv::dist::PrioritizedDist dist;
    yv::dist::DependencyMetadata metadata;
};

/// Каталог пакетов (in-memory или наполняемый из RegistryClient / DistributionDatabase).
class PackageCatalog {
public:
    void add_release(const yv::PackageName& name, CatalogRelease release);
    const std::map<yv::Version, CatalogRelease>* find_package(const yv::PackageName& name) const;
    const CatalogRelease* find_release(const yv::PackageName& name, const yv::Version& ver) const;

private:
    std::map<yv::PackageName, std::map<yv::Version, CatalogRelease>> catalog_;
};

/// Главный универсальный резолвер зависимостей `yv` (порт uv-resolver::Resolver).
/// Поддерживает:
/// - маркерно-специфичное разрешение (для конкретного MarkerEnvironment);
/// - универсальное разрешение с автоматическим ветвлением по несовместимым маркерам (forking);
/// - extras, constraints, overrides, excludes, preferences из uv.lock, yanked и prerelease политики.
class Resolver {
public:
    Resolver(const PackageCatalog& catalog, ResolverOptions options = {});

    /// Разрешить зависимости манифеста в итоговый граф `ResolutionGraph`.
    ResolutionGraph resolve(const Manifest& manifest) const;

private:
    /// Собрать непересекающиеся маркерные ветки (форки) для универсального разрешения.
    std::vector<yv::MarkerTree> compute_universal_forks(const Manifest& manifest) const;

    /// Выполнить PubGrub для одного форка с заданным маркерным контекстом.
    ResolutionGraph resolve_single_fork(const Manifest& manifest,
                                        const yv::MarkerTree& fork_marker,
                                        const std::optional<yv::MarkerEnvironment>& env) const;

    const PackageCatalog& catalog_;
    ResolverOptions options_;
};

/// Форматирование `ResolutionGraph` в формат `requirements.txt` (паритет с DisplayResolutionGraph).
class DisplayResolutionGraph {
public:
    static std::string format(const ResolutionGraph& graph,
                              bool emit_hashes = false,
                              bool emit_annotations = true,
                              bool strip_extras = false,
                              const std::set<yv::PackageName>& no_emit_packages = {});
};

} // namespace yv::resolver
