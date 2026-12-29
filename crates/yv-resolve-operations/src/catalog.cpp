// yv-resolve-operations: наполнение PackageCatalog из DistributionDatabase и локальных пакетов.

#include "yv/resolve_operations.hpp"

#include "yv/workspace.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <queue>
#include <set>

namespace yv::resolve_ops {

namespace fs = std::filesystem;

namespace {

/// Оценить совместимость wheel с тегами платформы (меньше индекс -> выше приоритет).
std::optional<std::size_t> wheel_tag_priority(
    const yv::filename::WheelFilename& wf,
    const std::vector<yv::tags::PlatformTag>& tags) {
    if (tags.empty()) return 0;
    for (std::size_t i = 0; i < tags.size(); ++i) {
        const auto& t = tags[i];
        bool py_ok = std::find(wf.python_tag.begin(), wf.python_tag.end(), t.python) != wf.python_tag.end() ||
                     std::find(wf.python_tag.begin(), wf.python_tag.end(), "py3") != wf.python_tag.end() ||
                     std::find(wf.python_tag.begin(), wf.python_tag.end(), "py2.py3") != wf.python_tag.end();
        bool abi_ok = std::find(wf.abi_tag.begin(), wf.abi_tag.end(), t.abi) != wf.abi_tag.end() ||
                      std::find(wf.abi_tag.begin(), wf.abi_tag.end(), "none") != wf.abi_tag.end() ||
                      std::find(wf.abi_tag.begin(), wf.abi_tag.end(), "abi3") != wf.abi_tag.end();
        bool plat_ok = std::find(wf.platform_tag.begin(), wf.platform_tag.end(), t.platform) != wf.platform_tag.end() ||
                       std::find(wf.platform_tag.begin(), wf.platform_tag.end(), "any") != wf.platform_tag.end();
        if (py_ok && abi_ok && plat_ok) {
            return i;
        }
    }
    return std::nullopt;
}

/// Зарегистрировать локальный пакет (директорию с `pyproject.toml`) в каталоге.
void add_local_package_to_catalog(
    const yv::PackageName& pkg_name,
    const fs::path& dir,
    PopulatedCatalog& out,
    std::queue<yv::PackageName>& queue,
    std::set<std::string>& visited) {
    auto pyproject = yv::workspace::PyProjectToml::try_from_path(dir / "pyproject.toml");
    yv::Version ver({0, 1, 0});
    yv::resolver::CatalogRelease rel;
    if (pyproject.has_value() && pyproject->project.has_value()) {
        const auto& proj = *pyproject->project;
        if (proj.version.has_value() && !proj.version->empty()) {
            try {
                ver = yv::Version::parse(*proj.version);
            } catch (...) {
            }
        }
        if (proj.requires_python.has_value() && !proj.requires_python->empty()) {
            if (auto rp = yv::dist::RequiresPython::try_from_str(*proj.requires_python)) {
                rel.requires_python = *rp;
            }
        }
        for (const auto& dep_str : proj.dependencies) {
            try {
                auto req = yv::Requirement::parse(dep_str);
                auto dep_name = yv::PackageName::parse(req.name);
                yv::resolver::MarkedDependency md;
                md.package = yv::resolver::PubGrubPackage::from_package(dep_name);
                md.range = req.version_spec.has_value()
                               ? yv::VersionRanges::from_specifiers(*req.version_spec)
                               : yv::VersionRanges::full();
                md.marker = req.marker;
                for (const auto& ex : req.extras) {
                    md.extras.push_back(yv::ExtraName::parse(ex));
                }
                rel.dependencies.push_back(std::move(md));
                if (visited.insert(dep_name.normalized()).second) {
                    queue.push(std::move(dep_name));
                }
            } catch (...) {
            }
        }
    }
    rel.version = ver;

    yv::dist::DirectorySourceDist dsd;
    dsd.name = pkg_name.as_str();
    dsd.install_path = dir.string();
    dsd.editable = true;
    dsd.version = ver;
    dsd.url = "file://" + dir.generic_string();
    yv::dist::SourceDist sd;
    sd.inner() = dsd;
    rel.dist = yv::dist::PrioritizedDist(yv::dist::Dist(sd), 0, yv::dist::CompatibleDistKind::LocalSource);

    ReleaseArtifacts art;
    art.local_path = dir;
    art.editable = true;
    out.artifacts[{pkg_name.normalized(), ver.to_string()}] = std::move(art);
    out.catalog.add_release(pkg_name, std::move(rel));
}

} // namespace

PopulatedCatalog populate_catalog(
    const ResolveRequest& request,
    yv::dist::DistributionDatabase& db) {
    PopulatedCatalog out;
    std::queue<yv::PackageName> queue;
    std::set<std::string> visited;

    // 1. Сначала регистрируем локальные пакеты воркспейса/проекта.
    for (const auto& [name_str, dir] : request.local_packages) {
        auto pkg_name = yv::PackageName::parse(name_str);
        visited.insert(pkg_name.normalized());
        add_local_package_to_catalog(pkg_name, dir, out, queue, visited);
    }

    // 2. Ставим в очередь все корневые требования (с учётом overrides и excludes).
    auto effective_roots = request.manifest.apply_overrides(request.manifest.requirements);
    for (const auto& req : effective_roots) {
        auto pkg_name = yv::PackageName::parse(req.name());
        if (request.manifest.is_excluded(pkg_name)) continue;
        if (visited.insert(pkg_name.normalized()).second) {
            queue.push(std::move(pkg_name));
        }
    }

    const yv::dist::IndexUrl fallback_index = request.index_locations.default_index().has_value()
                                                  ? request.index_locations.default_index()->url()
                                                  : yv::dist::IndexUrl::pypi();

    // 3. BFS-обход зависимостей через DistributionDatabase::fetch_package_versions.
    while (!queue.empty()) {
        yv::PackageName pkg_name = std::move(queue.front());
        queue.pop();

        if (request.manifest.is_excluded(pkg_name)) continue;

        auto files = db.fetch_package_versions(pkg_name, request.index_locations);
        ++out.packages_fetched;
        if (files.empty()) continue;

        // Группировка файлов по PEP 440 версии с фильтрацией по exclude_newer и build_options.
        std::map<yv::Version, std::vector<yv::dist::File>> by_version;
        for (const auto& f : files) {
            if (request.resolver_options.exclude_newer.has_value() &&
                request.resolver_options.exclude_newer->is_set()) {
                if (f.upload_time_utc_ms().has_value() &&
                    request.resolver_options.exclude_newer->is_excluded(f.upload_time())) {
                    continue;
                }
            }
            auto parsed = yv::filename::DistFilename::parse(f.filename());
            if (!parsed.has_value()) continue;
            by_version[parsed->version()].push_back(f);
        }

        const auto* pref = request.manifest.preferences.get(pkg_name);
        const bool allow_binary = !request.build_options.no_binary_package(pkg_name);
        const bool allow_source = !request.build_options.no_build_package(pkg_name);

        // Определяем порядок версий для обхода (сначала закреплённая предпочтением, затем от новых к старым).
        std::vector<yv::Version> ordered_versions;
        ordered_versions.reserve(by_version.size());
        if (pref && pref->is_pinned() && by_version.contains(pref->version)) {
            ordered_versions.push_back(pref->version);
        }
        for (auto it = by_version.rbegin(); it != by_version.rend(); ++it) {
            if (pref && pref->is_pinned() && it->first == pref->version) continue;
            ordered_versions.push_back(it->first);
        }

        std::size_t metadata_inspected = 0;
        for (const auto& ver : ordered_versions) {
            const auto& ver_files = by_version.at(ver);
            yv::resolver::CatalogRelease rel;
            rel.version = ver;

            ReleaseArtifacts artifacts;
            artifacts.index = fallback_index;

            std::vector<std::pair<std::size_t, yv::dist::RegistryBuiltWheel>> compat_wheels;
            std::vector<yv::dist::RegistryBuiltWheel> all_wheels;
            std::optional<yv::dist::RegistrySourceDist> rsd;

            for (const auto& f : ver_files) {
                if (f.is_yanked()) {
                    rel.yanked = true;
                    if (auto r = f.yanked_reason(); r.has_value()) {
                        rel.yanked_reason = std::string(*r);
                    }
                }
                if (auto rp = f.requires_python(); rp.has_value() && rel.requires_python.is_empty()) {
                    rel.requires_python = yv::dist::RequiresPython(*rp);
                }
                if (f.upload_time_utc_ms().has_value() && !rel.upload_time.has_value()) {
                    rel.upload_time = f.upload_time();
                }
                if (!f.sha256().empty()) {
                    std::string h = "sha256:" + f.sha256();
                    if (std::find(rel.hashes.begin(), rel.hashes.end(), h) == rel.hashes.end()) {
                        rel.hashes.push_back(std::move(h));
                    }
                } else {
                    for (const auto& d : f.hashes().digests()) {
                        std::string h = d.to_string();
                        if (std::find(rel.hashes.begin(), rel.hashes.end(), h) == rel.hashes.end()) {
                            rel.hashes.push_back(std::move(h));
                        }
                    }
                }

                auto file_ptr = std::make_shared<yv::dist::File>(f);
                if (f.filename().ends_with(".whl")) {
                    artifacts.wheels.push_back(f);
                    if (!allow_binary) continue;
                    yv::dist::RegistryBuiltWheel w;
                    w.filename = f.filename();
                    w.file = file_ptr;
                    w.index = fallback_index;
                    w.version = ver;
                    std::optional<std::size_t> prio = 0;
                    if (auto wf = yv::filename::WheelFilename::parse(f.filename());
                        auto* ptr = std::get_if<yv::filename::WheelFilename>(&wf)) {
                        w.parsed_filename = *ptr;
                        prio = wheel_tag_priority(*ptr, request.resolver_options.tags);
                    }
                    all_wheels.push_back(w);
                    if (prio.has_value()) {
                        compat_wheels.emplace_back(*prio, std::move(w));
                    }
                } else {
                    if (!artifacts.sdist.has_value()) artifacts.sdist = f;
                    if (allow_source && !rsd.has_value()) {
                        yv::dist::RegistrySourceDist s;
                        s.name = pkg_name.as_str();
                        s.version = ver.to_string();
                        s.file = file_ptr;
                        s.index = fallback_index;
                        rsd = std::move(s);
                    }
                }
            }

            std::vector<yv::dist::RegistryBuiltWheel> chosen_wheels;
            if (!compat_wheels.empty()) {
                std::sort(compat_wheels.begin(), compat_wheels.end(),
                          [](const auto& a, const auto& b) { return a.first < b.first; });
                for (auto& [p, w] : compat_wheels) {
                    (void)p;
                    chosen_wheels.push_back(std::move(w));
                }
            } else if (request.resolver_options.universal && !all_wheels.empty()) {
                chosen_wheels = std::move(all_wheels);
            }

            std::optional<yv::dist::Dist> best_dist;
            if (!chosen_wheels.empty()) {
                std::optional<std::shared_ptr<yv::dist::RegistrySourceDist>> sdist_opt;
                if (rsd.has_value()) {
                    sdist_opt = std::make_shared<yv::dist::RegistrySourceDist>(*rsd);
                }
                auto built = yv::dist::BuiltDist::registry(std::move(chosen_wheels), std::move(sdist_opt));
                best_dist = yv::dist::Dist(built);
                rel.dist = yv::dist::PrioritizedDist(*best_dist, 0, yv::dist::CompatibleDistKind::Built);
            } else if (rsd.has_value()) {
                yv::dist::SourceDist sd;
                sd.inner() = *rsd;
                best_dist = yv::dist::Dist(sd);
                rel.dist = yv::dist::PrioritizedDist(*best_dist, 1, yv::dist::CompatibleDistKind::Source);
            } else {
                continue;
            }

            // Извлекаем метаданные зависимостей (requires_dist, provides_extras) для верхних версий.
            if (!request.resolver_options.no_deps &&
                metadata_inspected < request.max_versions_per_package) {
                ++metadata_inspected;
                ++out.metadata_fetches;
                auto meta_res = db.get_or_build_wheel_metadata(*best_dist, pkg_name.as_str());
                if (auto* wm = std::get_if<yv::dist::WheelMetadata>(&meta_res)) {
                    rel.metadata.name = pkg_name.as_str();
                    rel.metadata.version = ver;
                    if (!wm->core.requires_python.empty() && rel.requires_python.is_empty()) {
                        if (auto rp = yv::dist::RequiresPython::try_from_str(wm->core.requires_python)) {
                            rel.requires_python = *rp;
                            rel.metadata.requires_python = *rp;
                        }
                    }
                    for (const auto& ex : wm->core.provides_extra) {
                        try {
                            rel.metadata.provides_extras.push_back(yv::ExtraName::parse(ex));
                        } catch (...) {
                        }
                    }
                    for (const auto& dep_str : wm->core.requires_dist) {
                        try {
                            auto dep_req = yv::Requirement::parse(dep_str);
                            auto dep_name = yv::PackageName::parse(dep_req.name);
                            rel.metadata.requires_dist.emplace_back(dep_req, yv::dist::RequirementSource{}, dep_str);
                            if (request.manifest.is_excluded(dep_name)) continue;

                            yv::resolver::MarkedDependency md;
                            md.package = yv::resolver::PubGrubPackage::from_package(dep_name);
                            md.range = dep_req.version_spec.has_value()
                                           ? yv::VersionRanges::from_specifiers(*dep_req.version_spec)
                                           : yv::VersionRanges::full();
                            md.marker = dep_req.marker;
                            for (const auto& ex : dep_req.extras) {
                                md.extras.push_back(yv::ExtraName::parse(ex));
                            }
                            rel.dependencies.push_back(std::move(md));

                            if (visited.insert(dep_name.normalized()).second) {
                                queue.push(std::move(dep_name));
                            }
                        } catch (...) {
                        }
                    }
                }
            }

            out.artifacts[{pkg_name.normalized(), ver.to_string()}] = std::move(artifacts);
            out.catalog.add_release(pkg_name, std::move(rel));
        }
    }

    return out;
}

} // namespace yv::resolve_ops
