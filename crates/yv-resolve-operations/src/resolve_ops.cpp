// yv-resolve-operations: операции resolve, preferences_from_lock, resolve_latest и маркеры.

#include "yv/resolve_operations.hpp"

#include <algorithm>
#include <chrono>
#include <ostream>
#include <set>

namespace yv::resolve_ops {

ResolveOutcome resolve(
    const ResolveRequest& request,
    yv::dist::DistributionDatabase& db,
    const yv::command_support::Printer& printer,
    std::ostream& err) {
    const auto start = std::chrono::steady_clock::now();

    PopulatedCatalog populated = populate_catalog(request, db);

    yv::resolver::Resolver resolver(populated.catalog, request.resolver_options);
    yv::resolver::ResolutionGraph graph;
    try {
        graph = resolver.resolve(request.manifest);
    } catch (const yv::resolver::ResolveError& e) {
        throw ResolveOpError(ResolveOpError::Kind::NoSolution, e.what());
    } catch (const std::exception& e) {
        throw ResolveOpError(ResolveOpError::Kind::NoSolution, e.what());
    }

    const auto end = std::chrono::steady_clock::now();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);

    // Подсчёт уникальных разрешённых пакетов.
    std::set<std::pair<std::string, std::string>> unique_pkgs;
    for (const auto& node : graph.nodes()) {
        if (node.package.is_package()) {
            unique_pkgs.emplace(node.package.as_package().name.normalized(), node.version.to_string());
        }
    }

    printer.print_resolved(unique_pkgs.size(), elapsed, err);

    ResolveOutcome outcome;
    outcome.graph = std::move(graph);
    outcome.catalog = std::move(populated);
    outcome.duration = elapsed;
    outcome.package_count = unique_pkgs.size();
    return outcome;
}

yv::resolver::Preferences preferences_from_lock(
    const yv::lock::Lock& lock,
    bool upgrade_all,
    const std::set<yv::PackageName>& upgrade_packages) {
    yv::resolver::Preferences prefs;
    if (upgrade_all) {
        return prefs;
    }

    for (const auto& pin : lock.preferences()) {
        if (pin.name.as_str().empty()) continue;
        if (upgrade_packages.contains(pin.name)) continue;
        prefs.insert(pin.name, yv::resolver::Preference::pinned(pin.version));
    }
    return prefs;
}

std::vector<LatestVersionInfo> resolve_latest(
    const std::vector<yv::PackageName>& packages,
    const yv::dist::IndexLocations& index_locations,
    yv::dist::DistributionDatabase& db,
    bool include_prereleases,
    const std::optional<yv::dist::ExcludeNewer>& exclude_newer) {
    std::vector<LatestVersionInfo> results;
    results.reserve(packages.size());

    for (const auto& pkg : packages) {
        LatestVersionInfo info;
        info.name = pkg;

        try {
            auto files = db.fetch_package_versions(pkg, index_locations);
            std::set<yv::Version> stable_versions;
            std::set<yv::Version> pre_versions;

            for (const auto& f : files) {
                if (f.is_yanked()) continue;
                if (exclude_newer.has_value() && exclude_newer->is_set() &&
                    f.upload_time_utc_ms().has_value() &&
                    exclude_newer->is_excluded(f.upload_time())) {
                    continue;
                }
                auto parsed = yv::filename::DistFilename::parse(f.filename());
                if (!parsed.has_value()) continue;
                const auto& v = parsed->version();
                if (v.is_prerelease()) {
                    pre_versions.insert(v);
                } else {
                    stable_versions.insert(v);
                }
            }

            info.total_versions = stable_versions.size() + pre_versions.size();
            if (!pre_versions.empty()) {
                info.latest_prerelease = *pre_versions.rbegin();
            }
            if (!stable_versions.empty()) {
                info.latest = *stable_versions.rbegin();
            }
            if (include_prereleases && info.latest_prerelease.has_value()) {
                if (!info.latest.has_value() || *info.latest_prerelease > *info.latest) {
                    info.latest = info.latest_prerelease;
                }
            }
            if (!info.latest.has_value() && info.latest_prerelease.has_value()) {
                info.latest = info.latest_prerelease;
            }
        } catch (const std::exception& e) {
            info.error = e.what();
        }

        results.push_back(std::move(info));
    }

    return results;
}

yv::MarkerTree simplify_marker_for_python(
    const yv::MarkerTree& marker,
    const yv::dist::RequiresPython& requires_python) {
    if (marker.is_true() || marker.is_false() || requires_python.is_empty()) {
        return marker;
    }
    auto py_marker = requires_python.marker_tree();
    if (py_marker.is_true()) {
        return marker;
    }
    // Если маркер полностью покрывается ограничением requires-python, упрощаем его.
    return marker.simplify_python_versions(requires_python.lower_bound(), std::nullopt);
}

} // namespace yv::resolve_ops
