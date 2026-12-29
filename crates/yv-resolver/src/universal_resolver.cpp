#include "yv/resolver/universal_resolver.hpp"

#include <algorithm>
#include <set>

namespace yv::resolver {

void PackageCatalog::add_release(const yv::PackageName& name, CatalogRelease release) {
    auto ver = release.version;
    catalog_[name].insert_or_assign(std::move(ver), std::move(release));
}

const std::map<yv::Version, CatalogRelease>* PackageCatalog::find_package(
    const yv::PackageName& name) const {
    auto it = catalog_.find(name);
    return it == catalog_.end() ? nullptr : &it->second;
}

const CatalogRelease* PackageCatalog::find_release(const yv::PackageName& name,
                                                   const yv::Version& ver) const {
    const auto* pkg = find_package(name);
    if (!pkg) return nullptr;
    auto it = pkg->find(ver);
    return it == pkg->end() ? nullptr : &it->second;
}

// ============================================================
// Resolver
// ============================================================

Resolver::Resolver(const PackageCatalog& catalog, ResolverOptions options)
    : catalog_(catalog), options_(std::move(options)) {}

std::vector<yv::MarkerTree> Resolver::compute_universal_forks(const Manifest& manifest) const {
    if (!options_.universal) {
        return {yv::MarkerTree::TRUE()};
    }

    // Ищем условные корневые требования к одному и тому же пакету с непересекающимися маркерами
    std::map<yv::PackageName, std::vector<yv::MarkerTree>> markers_by_pkg;
    for (const auto& req : manifest.requirements) {
        yv::MarkerTree m = req.requirement.marker.without_extras();
        if (!m.is_true() && !m.is_false()) {
            markers_by_pkg[yv::PackageName::parse(req.name())].push_back(m);
        }
    }

    // Разбиваем пространство маркеров на взаимоисключающие форки, если есть конфликтующие ветки
    std::vector<yv::MarkerTree> forks{yv::MarkerTree::TRUE()};
    for (const auto& [pkg, mlist] : markers_by_pkg) {
        if (mlist.size() < 2) continue;
        // Проверяем, есть ли хотя бы одна непересекающаяся пара маркеров
        bool has_split = false;
        for (size_t i = 0; i < mlist.size() && !has_split; ++i) {
            for (size_t j = i + 1; j < mlist.size(); ++j) {
                if (mlist[i].is_disjoint(mlist[j])) {
                    has_split = true;
                    break;
                }
            }
        }
        if (!has_split) continue;

        for (const auto& split_m : mlist) {
            std::vector<yv::MarkerTree> next_forks;
            for (const auto& f : forks) {
                auto f_pos = f.and_tree(split_m);
                auto f_neg = f.and_tree(split_m.negate());
                if (!f_pos.is_false()) next_forks.push_back(f_pos);
                if (!f_neg.is_false()) next_forks.push_back(f_neg);
            }
            if (!next_forks.empty()) forks = std::move(next_forks);
        }
    }

    // Удаляем дубликаты форков
    std::vector<yv::MarkerTree> uniq;
    for (const auto& f : forks) {
        if (std::find(uniq.begin(), uniq.end(), f) == uniq.end()) {
            uniq.push_back(f);
        }
    }
    return uniq.empty() ? std::vector<yv::MarkerTree>{yv::MarkerTree::TRUE()} : uniq;
}

ResolutionGraph Resolver::resolve_single_fork(
    const Manifest& manifest,
    const yv::MarkerTree& fork_marker,
    const std::optional<yv::MarkerEnvironment>& env) const {
    InMemoryDependencyProvider provider(options_, manifest);

    // Активные extras (строковые имена для оценки PEP 508 маркеров)
    std::vector<std::string> active_extras;
    for (const auto& e : manifest.extras) active_extras.push_back(e.as_str());
    std::vector<std::string> active_groups;
    for (const auto& g : manifest.groups) active_groups.push_back(g.as_str());

    auto marker_applies = [&](const yv::MarkerTree& m,
                              const std::vector<std::string>& pkg_extras) -> bool {
        if (m.is_false()) return false;
        if (env.has_value()) {
            return m.evaluate(*env, pkg_extras, active_groups);
        }
        // Универсальный режим: проверяем совместимость маркера с текущим форком и extras
        yv::MarkerTree simplified = m.simplify_extras(pkg_extras);
        // Если после подстановки активных extras остались неудовлетворённые extra == '...',
        // значит эта зависимость требует неактивированный extra -> пропускаем
        auto remaining_extras = simplified.top_level_extra_names();
        if (!remaining_extras.empty()) return false;
        return !simplified.without_extras().is_disjoint(fork_marker);
    };

    // 1. Формируем корневые зависимости с учётом overrides, маркеров и extras
    auto effective_root_reqs = manifest.apply_overrides(manifest.requirements);
    std::vector<std::pair<PubGrubPackage, yv::VersionRanges>> root_deps;
    std::map<yv::PackageName, std::set<std::string>> requested_extras_by_pkg;

    for (const auto& req : effective_root_reqs) {
        const yv::PackageName req_pkg_name = yv::PackageName::parse(req.name());
        if (manifest.is_excluded(req_pkg_name)) continue;
        if (!marker_applies(req.requirement.marker, active_extras)) continue;

        yv::VersionRanges range = (req.source.is_registry() && req.version_spec().has_value())
            ? yv::VersionRanges::from_specifiers(*req.version_spec())
            : yv::VersionRanges::full();

        PubGrubPackage pkg = PubGrubPackage::package(req_pkg_name);
        root_deps.emplace_back(pkg, std::move(range));
        provider.mark_direct(req_pkg_name);
        for (const auto& ex : req.requirement.extras) {
            requested_extras_by_pkg[req_pkg_name].insert(ex);
        }
    }
    provider.set_root_dependencies(root_deps);

    // 2. Загружаем все пакеты каталога в InMemoryDependencyProvider с учётом extras и маркеров
    // Выполняем фиксированную точку распространения extras по транзитивным зависимостям
    std::set<yv::PackageName> visited_pkgs;
    std::vector<yv::PackageName> queue;
    for (const auto& [p, _] : root_deps) {
        if (p.is_package()) queue.push_back(p.name());
    }

    while (!queue.empty()) {
        yv::PackageName pname = std::move(queue.back());
        queue.pop_back();
        if (!visited_pkgs.insert(pname).second) continue;

        const auto* releases = catalog_.find_package(pname);
        if (!releases) continue;

        std::vector<std::string> pkg_extras(
            requested_extras_by_pkg[pname].begin(), requested_extras_by_pkg[pname].end());

        PubGrubPackage pg_pkg = PubGrubPackage::package(pname);
        for (const auto& [ver, crel] : *releases) {
            InMemoryDependencyProvider::PackageRelease pr;
            pr.version = ver;
            pr.yanked = crel.yanked;
            pr.yanked_reason = crel.yanked_reason;
            pr.requires_python = crel.requires_python;
            pr.hashes = crel.hashes;
            pr.upload_time = crel.upload_time;

            for (const auto& dep : crel.dependencies) {
                if (dep.package.is_package() && manifest.is_excluded(dep.package.name())) continue;
                if (!marker_applies(dep.marker, pkg_extras)) continue;
                pr.deps.emplace_back(dep.package, dep.range);
                if (dep.package.is_package()) {
                    bool added_new_extra = false;
                    for (const auto& ex : dep.extras) {
                        if (requested_extras_by_pkg[dep.package.name()].insert(ex.as_str()).second) {
                            added_new_extra = true;
                        }
                    }
                    if (!visited_pkgs.contains(dep.package.name()) || added_new_extra) {
                        if (added_new_extra) visited_pkgs.erase(dep.package.name());
                        queue.push_back(dep.package.name());
                    }
                }
            }
            provider.add_package(pg_pkg, std::move(pr));
        }
    }

    // 3. Запускаем PubGrub CDCL-солвер
    PubGrubSolver solver(provider);
    PubGrubSolution sol = solver.solve(PubGrubPackage::root(), yv::Version::parse("0.0.0"));

    // 4. Собираем ResolutionGraph
    ResolutionGraph graph;
    graph.set_requirements(effective_root_reqs);

    for (const auto& [pkg, ver] : sol) {
        if (!pkg.is_package()) continue;
        ResolutionNode node;
        node.package = pkg;
        node.version = ver;
        node.markers = fork_marker;

        if (const auto* crel = catalog_.find_release(pkg.name(), ver)) {
            node.hashes = crel->hashes;
            node.dist = crel->dist;
            node.metadata = crel->metadata;

            std::vector<std::string> pkg_extras(
                requested_extras_by_pkg[pkg.name()].begin(), requested_extras_by_pkg[pkg.name()].end());
            for (const auto& dep : crel->dependencies) {
                if (!dep.package.is_package() || !sol.contains(dep.package)) continue;
                if (!marker_applies(dep.marker, pkg_extras)) continue;
                ResolutionEdge edge;
                edge.from = pkg;
                edge.to = dep.package;
                edge.marker = dep.marker;
                edge.specifier = dep.range.to_specifiers();
                node.edges.push_back(std::move(edge));
            }
        }
        graph.add_node(std::move(node));
    }
    return graph;
}

ResolutionGraph Resolver::resolve(const Manifest& manifest) const {
    if (!options_.universal) {
        auto env = options_.marker_env.value_or(yv::MarkerEnvironment::current());
        return resolve_single_fork(manifest, yv::MarkerTree::TRUE(), env);
    }

    auto forks = compute_universal_forks(manifest);
    if (forks.size() == 1) {
        return resolve_single_fork(manifest, forks[0], std::nullopt);
    }

    // Объединяем узлы всех форков в единый универсальный граф разрешения
    ResolutionGraph merged;
    merged.set_requirements(manifest.apply_overrides(manifest.requirements));
    for (const auto& fork_marker : forks) {
        ResolutionGraph sub = resolve_single_fork(manifest, fork_marker, std::nullopt);
        for (const auto& node : sub.nodes()) {
            merged.add_node(node);
        }
    }
    return merged;
}

std::string DisplayResolutionGraph::format(const ResolutionGraph& graph,
                                           bool emit_hashes,
                                           bool emit_annotations,
                                           bool strip_extras,
                                           const std::set<yv::PackageName>& no_emit_packages) {
    return graph.format_requirements_txt(emit_hashes, emit_annotations, strip_extras, no_emit_packages);
}

} // namespace yv::resolver
