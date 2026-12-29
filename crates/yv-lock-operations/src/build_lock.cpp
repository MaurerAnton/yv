// yv-lock-operations: построение Lock v1 из ResolutionGraph + PopulatedCatalog и сравнение lock-файлов.

#include "yv/lock_operations.hpp"

#include <algorithm>
#include <map>
#include <ostream>
#include <set>

namespace yv::lock_ops {

namespace fs = std::filesystem;

namespace {

std::string resolution_mode_str(yv::resolver::ResolutionMode m) {
    switch (m) {
        case yv::resolver::ResolutionMode::Highest: return "";
        case yv::resolver::ResolutionMode::Lowest: return "lowest";
        case yv::resolver::ResolutionMode::LowestDirect: return "lowest-direct";
    }
    return "";
}

std::string prerelease_mode_str(yv::resolver::PrereleaseMode m) {
    switch (m) {
        case yv::resolver::PrereleaseMode::IfNecessaryOrExplicit:
        case yv::resolver::PrereleaseMode::IfNecessary: return "";
        case yv::resolver::PrereleaseMode::Disallow: return "disallow";
        case yv::resolver::PrereleaseMode::Allow: return "allow";
        case yv::resolver::PrereleaseMode::Explicit: return "explicit";
    }
    return "";
}

std::string fork_strategy_str(yv::resolver::ForkStrategy f) {
    switch (f) {
        case yv::resolver::ForkStrategy::RequiresPython: return "";
        case yv::resolver::ForkStrategy::Fewest: return "fewest";
        case yv::resolver::ForkStrategy::ForkOnlyMarkers: return "fork-only-markers";
    }
    return "";
}

std::string file_sha256_prefixed(const yv::dist::File& f) {
    if (!f.sha256().empty()) {
        return f.sha256().starts_with("sha256:") ? f.sha256() : ("sha256:" + f.sha256());
    }
    if (f.hashes().sha256.has_value()) {
        return "sha256:" + f.hashes().sha256->str();
    }
    return {};
}

yv::lock::Dependency parse_dep_string(const std::string& raw, bool keep_specifier) {
    yv::lock::Dependency dep;
    try {
        auto req = yv::Requirement::parse(raw);
        dep.name = yv::PackageName::normalize(req.name);
        if (keep_specifier && req.version_spec.has_value() && !req.version_spec->is_empty()) {
            dep.specifier = req.version_spec->to_string();
        }
        for (const auto& ex : req.extras) {
            dep.extra.push_back(ex);
        }
        if (!req.marker.is_true()) {
            if (auto ms = req.marker.try_to_string()) {
                dep.marker = *ms;
            }
        }
    } catch (...) {
        dep.name = yv::PackageName::normalize(raw);
    }
    return dep;
}

} // namespace

yv::lock::Lock build_lock_from_resolution(
    const yv::resolver::ResolutionGraph& graph,
    const yv::resolve_ops::PopulatedCatalog& catalog,
    const LockTarget& target,
    const LockRequest& request) {
    yv::lock::Lock lock;
    lock.version = yv::lock::LOCK_VERSION;
    lock.revision = yv::lock::LOCK_REVISION;
    lock.requires_python = target.requires_python();

    // Заполняем секцию [options].
    if (request.resolver_options.exclude_newer.has_value() &&
        request.resolver_options.exclude_newer->is_set()) {
        lock.options.exclude_newer = yv::dist::ExcludeNewer::format_rfc3339(
            request.resolver_options.exclude_newer->cutoff());
    }
    lock.options.resolution_mode = resolution_mode_str(request.resolver_options.resolution_mode);
    lock.options.prerelease = prerelease_mode_str(request.resolver_options.prerelease_mode);
    lock.options.fork_strategy = fork_strategy_str(request.resolver_options.fork_strategy);

    // Заполняем секцию [manifest] для воркспейса.
    if (target.kind == LockTarget::Kind::Workspace && target.workspace.has_value()) {
        for (const auto& [pkg_name, _] : target.workspace->packages()) {
            lock.manifest.members.push_back(pkg_name.normalized());
        }
        std::sort(lock.manifest.members.begin(), lock.manifest.members.end());
    } else if (target.kind == LockTarget::Kind::Script && target.script.has_value()) {
        lock.manifest.requirements = target.script->metadata.dependencies;
    }

    const yv::dist::IndexUrl default_idx = request.index_locations.default_index().has_value()
                                               ? request.index_locations.default_index()->url()
                                               : yv::dist::IndexUrl::pypi();

    // Собираем индекс разрешённых версий по имени пакета (для заполнения версий в dependencies).
    std::map<std::string, std::set<std::string>> resolved_versions;
    for (const auto& node : graph.nodes()) {
        if (!node.package.is_package()) continue;
        resolved_versions[node.package.as_package().name.normalized()].insert(
            node.version.to_string());
    }

    // Объединяем узлы с одинаковыми (name, version) в единый `yv::lock::Package`.
    struct NodeAcc {
        std::string name;
        std::string version;
        const yv::resolver::ResolutionNode* primary{nullptr};
        std::vector<yv::resolver::ResolutionEdge> edges;
        std::vector<std::string> markers;
    };
    std::map<std::pair<std::string, std::string>, NodeAcc> acc_map;
    for (const auto& node : graph.nodes()) {
        if (!node.package.is_package()) continue;
        std::string norm = node.package.as_package().name.normalized();
        std::string ver = node.version.to_string();
        auto& acc = acc_map[{norm, ver}];
        if (!acc.primary) {
            acc.name = norm;
            acc.version = ver;
            acc.primary = &node;
        }
        for (const auto& e : node.edges) {
            acc.edges.push_back(e);
        }
        if (!node.markers.is_true()) {
            if (auto ms = node.markers.try_to_string()) {
                if (std::find(acc.markers.begin(), acc.markers.end(), *ms) == acc.markers.end()) {
                    acc.markers.push_back(*ms);
                }
            }
        }
    }

    // 1. Добавляем корневые/воркспейс-пакеты из `LockTarget::Workspace` (если они ещё не в графе).
    std::set<std::string> workspace_pkg_names;
    if (target.kind == LockTarget::Kind::Workspace && target.workspace.has_value()) {
        for (const auto& [pkg_name, member] : target.workspace->packages()) {
            const std::string norm = pkg_name.normalized();
            workspace_pkg_names.insert(norm);

            yv::lock::Package lpkg;
            lpkg.name = norm;
            lpkg.version = (member.metadata.has_value() && member.metadata->version.has_value())
                               ? *member.metadata->version
                               : "0.1.0";

            std::error_code ec;
            fs::path rel = fs::relative(member.root_dir, target.root_dir, ec);
            std::string rel_str = (!ec && !rel.empty()) ? rel.generic_string() : ".";
            if (member.pyproject_toml.is_package(false)) {
                lpkg.source = yv::lock::Source::editable(rel_str);
            } else {
                lpkg.source = yv::lock::Source::virtual_pkg(rel_str);
            }

            yv::lock::PackageMetadata meta;
            if (member.metadata.has_value()) {
                for (const auto& dep_str : member.metadata->dependencies) {
                    auto d = parse_dep_string(dep_str, false);
                    auto vit = resolved_versions.find(d.name);
                    if (vit != resolved_versions.end() && vit->second.size() == 1) {
                        d.version = *vit->second.begin();
                    }
                    lpkg.dependencies.push_back(d);
                    meta.requires_dist.push_back(parse_dep_string(dep_str, true));
                }
                for (const auto& [ex_name, deps] : member.metadata->optional_dependencies) {
                    meta.provides_extras.push_back(ex_name.as_str());
                    for (const auto& dep_str : deps) {
                        auto d = parse_dep_string(dep_str, false);
                        lpkg.optional_dependencies[ex_name.as_str()].push_back(std::move(d));
                    }
                }
            }
            if (member.pyproject_toml.dependency_groups.has_value()) {
                for (const auto& [gname, specs] : member.pyproject_toml.dependency_groups->entries) {
                    for (const auto& sp : specs) {
                        if (sp.kind == yv::pypi::DependencyGroupSpecifier::Kind::Requirement) {
                            auto d = parse_dep_string(sp.requirement_str, false);
                            lpkg.dev_dependencies[gname.as_str()].push_back(d);
                            meta.requires_dev[gname.as_str()].push_back(
                                parse_dep_string(sp.requirement_str, true));
                        }
                    }
                }
            }
            if (!meta.requires_dist.empty() || !meta.requires_dev.empty() ||
                !meta.provides_extras.empty()) {
                lpkg.metadata = std::move(meta);
            }

            lock.packages.push_back(std::move(lpkg));
        }
    }

    // 2. Добавляем все разрешённые сторонние пакеты из `ResolutionGraph`.
    for (const auto& [key, acc] : acc_map) {
        if (workspace_pkg_names.contains(acc.name)) continue;

        yv::lock::Package lpkg;
        lpkg.name = acc.name;
        lpkg.version = acc.version;
        lpkg.resolution_markers = acc.markers;

        auto art_it = catalog.artifacts.find(key);
        const yv::dist::IndexUrl pkg_idx = (art_it != catalog.artifacts.end() &&
                                            art_it->second.index.has_value())
                                               ? *art_it->second.index
                                               : default_idx;

        if (art_it != catalog.artifacts.end() && art_it->second.local_path.has_value()) {
            std::error_code ec;
            fs::path rel = fs::relative(*art_it->second.local_path, target.root_dir, ec);
            std::string rel_str = (!ec && !rel.empty()) ? rel.generic_string()
                                                        : art_it->second.local_path->generic_string();
            lpkg.source = art_it->second.editable ? yv::lock::Source::editable(rel_str)
                                                  : yv::lock::Source::directory(rel_str);
        } else {
            lpkg.source = yv::lock::Source::registry(pkg_idx.url());
        }

        // Артефакты (sdist и wheels) с URL, sha256, size, upload-time.
        if (art_it != catalog.artifacts.end()) {
            const auto& art = art_it->second;
            if (art.sdist.has_value()) {
                yv::lock::Sdist s;
                s.url = art.sdist->url().resolve(pkg_idx).to_raw_string();
                s.hash = file_sha256_prefixed(*art.sdist);
                if (art.sdist->size() > 0) s.size = art.sdist->size();
                if (art.sdist->upload_time_utc_ms().has_value()) {
                    s.upload_time = yv::dist::ExcludeNewer::format_rfc3339(art.sdist->upload_time());
                }
                lpkg.sdist = std::move(s);
            }
            for (const auto& wf : art.wheels) {
                yv::lock::Wheel w;
                w.url = wf.url().resolve(pkg_idx).to_raw_string();
                w.hash = file_sha256_prefixed(wf);
                if (wf.size() > 0) w.size = wf.size();
                if (wf.upload_time_utc_ms().has_value()) {
                    w.upload_time = yv::dist::ExcludeNewer::format_rfc3339(wf.upload_time());
                }
                lpkg.wheels.push_back(std::move(w));
            }
        }

        // Рёбра зависимостей из графа.
        std::set<std::string> seen_deps;
        for (const auto& edge : acc.edges) {
            if (!edge.to.is_package()) continue;
            std::string dep_name = edge.to.as_package().name.normalized();
            std::string marker_str;
            if (!edge.marker.is_true()) {
                if (auto ms = edge.marker.try_to_string()) marker_str = *ms;
            }
            std::string dedupe_key = dep_name + "|" + marker_str;
            if (!seen_deps.insert(dedupe_key).second) continue;

            yv::lock::Dependency d;
            d.name = dep_name;
            auto vit = resolved_versions.find(dep_name);
            if (vit != resolved_versions.end() && vit->second.size() > 1) {
                // При множественных версиях одного пакета уточняем версию.
                d.version = *vit->second.begin();
            }
            if (!marker_str.empty()) d.marker = marker_str;
            lpkg.dependencies.push_back(std::move(d));
        }

        lock.packages.push_back(std::move(lpkg));
    }

    std::sort(lock.packages.begin(), lock.packages.end());
    return lock;
}

LockDiff diff_locks(const std::optional<yv::lock::Lock>& old_lock,
                    const yv::lock::Lock& new_lock) {
    LockDiff diff;
    std::map<std::string, std::string> old_pkgs;
    std::map<std::string, std::string> new_pkgs;

    if (old_lock.has_value()) {
        for (const auto& p : old_lock->packages) {
            old_pkgs[yv::PackageName::normalize(p.name)] = p.version;
        }
    }
    for (const auto& p : new_lock.packages) {
        new_pkgs[yv::PackageName::normalize(p.name)] = p.version;
    }

    for (const auto& [name, new_ver] : new_pkgs) {
        auto it = old_pkgs.find(name);
        if (it == old_pkgs.end()) {
            diff.entries.push_back({LockDiffEntry::Kind::Added, name, new_ver, std::nullopt});
        } else if (it->second != new_ver) {
            diff.entries.push_back({LockDiffEntry::Kind::Updated, name, new_ver, it->second});
        }
    }
    for (const auto& [name, old_ver] : old_pkgs) {
        if (!new_pkgs.contains(name)) {
            diff.entries.push_back({LockDiffEntry::Kind::Removed, name, old_ver, std::nullopt});
        }
    }

    std::sort(diff.entries.begin(), diff.entries.end(),
              [](const LockDiffEntry& a, const LockDiffEntry& b) {
                  return a.name < b.name;
              });
    return diff;
}

void print_lock_diff(const LockDiff& diff,
                     bool dry_run,
                     const yv::command_support::Printer& printer,
                     std::ostream& err) {
    if (diff.empty()) return;
    if (dry_run) {
        printer.write_stderr("Would update lockfile with the following changes:\n", err);
    }
    for (const auto& e : diff.entries) {
        switch (e.kind) {
            case LockDiffEntry::Kind::Added:
                printer.print_package_added(e.name, e.version, err);
                break;
            case LockDiffEntry::Kind::Removed:
                printer.print_package_removed(e.name, e.version, err);
                break;
            case LockDiffEntry::Kind::Updated:
                printer.write_stderr(
                    printer.format_package_upgraded(
                        e.name, e.previous_version.value_or(""), e.version) + "\n",
                    err);
                break;
        }
    }
}

} // namespace yv::lock_ops
