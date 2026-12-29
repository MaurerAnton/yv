// yv-dispatch: реализация BuildDispatch — связка SourceBuild, Resolver, DistributionDatabase и Installer.

#include "yv/dispatch.hpp"

#include "yv/fs.hpp"
#include "yv/platform_tags.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <queue>
#include <set>
#include <sstream>
#include <system_error>

namespace yv::dispatch {

namespace fs = std::filesystem;

namespace {

/// Сконструировать `yv::install::Layout` для целевого виртуального окружения сборки.
yv::install::Layout make_build_venv_layout(const fs::path& build_venv,
                                           const fs::path& build_python,
                                           const std::optional<yv::python::Interpreter>& interp) {
    yv::install::Layout layout;
    layout.sys_executable = build_python;
    layout.os_name = interp ? interp->os_name : "posix";

    if (auto sp = yv::python::find_venv_site_packages(
            build_venv,
            interp ? interp->version() : yv::python::PythonVersion::from_components(3, 12, 0));
        sp.has_value()) {
        layout.scheme.purelib = *sp;
        layout.scheme.platlib = *sp;
    } else {
        std::error_code ec;
        fs::path lib_dir = build_venv / "lib";
        if (fs::is_directory(lib_dir, ec)) {
            for (const auto& entry : fs::directory_iterator(lib_dir, ec)) {
                fs::path cand = entry.path() / "site-packages";
                if (fs::is_directory(cand, ec)) {
                    layout.scheme.purelib = cand;
                    layout.scheme.platlib = cand;
                    break;
                }
            }
        }
        if (layout.scheme.purelib.empty()) {
            layout.scheme.purelib = build_venv / "lib" / "site-packages";
            layout.scheme.platlib = layout.scheme.purelib;
        }
    }

    layout.scheme.scripts = build_venv / (layout.is_windows() ? "Scripts" : "bin");
    layout.scheme.data = build_venv;
    layout.scheme.include = build_venv / "include";
    layout.scheme.headers = build_venv / "include";
    return layout;
}

/// Заполнить `PackageCatalog` из `DistributionDatabase` для сборочных зависимостей.
void populate_build_catalog(
    const std::vector<yv::Requirement>& root_reqs,
    yv::dist::DistributionDatabase& db,
    const yv::dist::IndexLocations& index_locations,
    yv::resolver::PackageCatalog& catalog) {
    std::queue<yv::PackageName> queue;
    std::set<std::string> visited;

    for (const auto& r : root_reqs) {
        auto pkg_name = yv::PackageName::parse(r.name);
        if (visited.insert(pkg_name.normalized()).second) {
            queue.push(std::move(pkg_name));
        }
    }

    const yv::dist::IndexUrl fallback_index = index_locations.default_index().has_value()
                                                  ? index_locations.default_index()->url()
                                                  : yv::dist::IndexUrl::pypi();

    while (!queue.empty()) {
        yv::PackageName pkg_name = std::move(queue.front());
        queue.pop();

        auto files = db.fetch_package_versions(pkg_name, index_locations);
        if (files.empty()) continue;

        // Группируем файлы по версиям (wheels и sdist).
        std::map<yv::Version, std::vector<yv::dist::File>> by_version;
        for (const auto& f : files) {
            auto parsed = yv::filename::DistFilename::try_from_filename(f.filename(), pkg_name);
            if (!parsed.has_value()) continue;
            by_version[parsed->version()].push_back(f);
        }

        // Извлекаем метаданные для верхних кандидатов и добавляем релизы в каталог.
        std::size_t inspected = 0;
        for (auto it = by_version.rbegin(); it != by_version.rend(); ++it) {
            const auto& ver = it->first;
            const auto& ver_files = it->second;

            yv::resolver::CatalogRelease rel;
            rel.version = ver;

            std::vector<yv::dist::RegistryBuiltWheel> wheels;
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
                if (!f.sha256().empty()) {
                    rel.hashes.push_back("sha256:" + f.sha256());
                } else {
                    for (const auto& [alg, dig] : f.hashes().items()) {
                        rel.hashes.push_back(std::string(alg) + ":" + std::string(dig));
                    }
                }

                auto file_ptr = std::make_shared<yv::dist::File>(f);
                if (f.filename().ends_with(".whl")) {
                    yv::dist::RegistryBuiltWheel w;
                    w.filename = f.filename();
                    w.file = file_ptr;
                    w.index = fallback_index;
                    w.version = ver;
                    if (auto wf = yv::filename::WheelFilename::parse(f.filename());
                        auto* ptr = std::get_if<yv::filename::WheelFilename>(&wf)) {
                        w.parsed_filename = *ptr;
                    }
                    wheels.push_back(std::move(w));
                } else if (!rsd.has_value()) {
                    yv::dist::RegistrySourceDist s;
                    s.name = pkg_name.as_str();
                    s.version = ver.to_string();
                    s.file = file_ptr;
                    s.index = fallback_index;
                    rsd = std::move(s);
                }
            }

            std::optional<yv::dist::Dist> best_dist;
            if (!wheels.empty()) {
                std::optional<std::shared_ptr<yv::dist::RegistrySourceDist>> sdist_opt;
                if (rsd.has_value()) {
                    sdist_opt = std::make_shared<yv::dist::RegistrySourceDist>(*rsd);
                }
                auto built = yv::dist::BuiltDist::registry(std::move(wheels), std::move(sdist_opt));
                best_dist = yv::dist::Dist(built);
                rel.dist = yv::dist::PrioritizedDist(*best_dist, 0, yv::dist::CompatibleDistKind::Built);
            } else if (rsd.has_value()) {
                yv::dist::SourceDist sd;
                sd.inner() = *rsd;
                best_dist = yv::dist::Dist(sd);
                rel.dist = yv::dist::PrioritizedDist(*best_dist, 1, yv::dist::CompatibleDistKind::Source);
            }

            // Для верхних 5 версий извлекаем метаданные для транзитивных зависимостей сборки.
            if (best_dist.has_value() && inspected < 5) {
                ++inspected;
                auto meta_res = db.get_or_build_wheel_metadata(*best_dist, pkg_name.as_str());
                if (auto* wm = std::get_if<yv::dist::WheelMetadata>(&meta_res)) {
                    for (const auto& dep_str : wm->core.requires_dist) {
                        try {
                            auto dep_req = yv::Requirement::parse(dep_str);
                            auto dep_name = yv::PackageName::parse(dep_req.name);
                            yv::resolver::MarkedDependency md;
                            md.package = yv::resolver::PubGrubPackage::package(dep_name);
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

            catalog.add_release(pkg_name, std::move(rel));
        }
    }
}

} // namespace

BuildDispatch::BuildDispatch(BuildDispatchConfig config) : config_(std::move(config)) {}

fs::path BuildDispatch::effective_python() const {
    if (config_.interpreter.has_value() && !config_.interpreter->sys_executable.empty()) {
        return config_.interpreter->sys_executable;
    }
    if (!config_.python_executable.empty()) {
        return config_.python_executable;
    }
    if (auto def = yv::python::Interpreter::find_default_python(); def.has_value()) {
        return def->sys_executable;
    }
    return "python3";
}

yv::build_frontend::BuildFrontendOptions BuildDispatch::make_frontend_options(
    const yv::dist::ConfigSettings* override_settings) const {
    yv::build_frontend::BuildFrontendOptions opts;
    opts.python_executable = effective_python().string();
    opts.no_build_isolation = !config_.build_isolation.is_isolated();
    opts.config_settings = override_settings ? *override_settings : config_.config_settings;
    if (config_.cache) {
        opts.cache_dir = config_.cache->root();
    }
    return opts;
}

yv::dist::BuildHooks BuildDispatch::make_build_hooks() {
    yv::dist::BuildHooks hooks;
    hooks.python_executable = effective_python().string();
    hooks.config_settings = config_.config_settings;
    hooks.no_build_isolation = !config_.build_isolation.is_isolated();

    hooks.prepare_metadata =
        [this](const yv::dist::MetadataHookInput& in) -> std::variant<fs::path, std::string> {
        std::optional<yv::build_frontend::BuildBackendConfig> cfg_override;
        if (!in.build_backend.empty()) {
            yv::build_frontend::BuildBackendConfig cfg;
            cfg.build_backend = in.build_backend;
            cfg.backend_path = in.backend_path;
            cfg.requires_raw = in.build_system_requires;
            for (const auto& r : in.build_system_requires) {
                try {
                    cfg.requires_.push_back(yv::Requirement::parse(r));
                } catch (...) {
                }
            }
            cfg_override = std::move(cfg);
        }
        auto res = prepare_metadata_artifact(
            in.source_root, in.metadata_directory, in.editable, std::move(cfg_override));
        if (auto* art = std::get_if<yv::build_frontend::BuildArtifact>(&res)) {
            return art->path;
        }
        return std::string(std::get<BuildDispatchError>(res).what());
    };

    hooks.build_wheel =
        [this](const yv::dist::WheelBuildHookInput& in) -> std::variant<fs::path, std::string> {
        std::optional<yv::build_frontend::BuildBackendConfig> cfg_override;
        if (!in.build_backend.empty()) {
            yv::build_frontend::BuildBackendConfig cfg;
            cfg.build_backend = in.build_backend;
            cfg.backend_path = in.backend_path;
            cfg.requires_raw = in.build_system_requires;
            for (const auto& r : in.build_system_requires) {
                try {
                    cfg.requires_.push_back(yv::Requirement::parse(r));
                } catch (...) {
                }
            }
            cfg_override = std::move(cfg);
        }
        auto res = build_wheel_artifact(
            in.source_root, in.output_dir, in.editable, std::move(cfg_override));
        if (auto* art = std::get_if<yv::build_frontend::BuildArtifact>(&res)) {
            return art->path;
        }
        return std::string(std::get<BuildDispatchError>(res).what());
    };

    return hooks;
}

std::unique_ptr<yv::dist::DistributionDatabase> BuildDispatch::make_distribution_database() {
    if (!config_.client || !config_.cache) {
        throw BuildDispatchError(
            BuildDispatchError::Kind::InvalidSource,
            "BuildDispatch requires both RegistryClient and Cache to create DistributionDatabase");
    }
    auto db = std::make_unique<yv::dist::DistributionDatabase>(
        *config_.client, *config_.cache, make_build_hooks());
    if (config_.exclude_newer.has_value()) {
        db->set_exclude_newer(config_.exclude_newer);
    }
    return db;
}

yv::resolver::ResolutionGraph BuildDispatch::resolve_build_requirements(
    const std::vector<yv::Requirement>& requirements,
    yv::types::BuildStack& build_stack) {
    if (requirements.empty()) {
        return {};
    }
    if (!config_.client || !config_.cache) {
        throw BuildDispatchError(
            BuildDispatchError::Kind::Resolve,
            "Cannot resolve build requirements without RegistryClient and Cache");
    }

    for (const auto& req : requirements) {
        auto id = yv::dist::DistributionId(yv::PackageName::normalize(req.name), "", "");
        if (build_stack.contains(id)) {
            throw BuildDispatchError(
                BuildDispatchError::Kind::CyclicBuildDependency,
                "Cyclic build dependency detected for package `" + req.name + "`");
        }
    }

    auto db = make_distribution_database();
    yv::resolver::PackageCatalog catalog;
    populate_build_catalog(requirements, *db, config_.index_locations, catalog);

    yv::resolver::Manifest manifest;
    for (const auto& req : requirements) {
        manifest.requirements.emplace_back(req);
    }

    yv::resolver::ResolverOptions res_opts;
    res_opts.universal = false;
    res_opts.exclude_newer = config_.exclude_newer;
    if (config_.interpreter.has_value()) {
        res_opts.marker_env = config_.interpreter->markers();
    }

    yv::resolver::Resolver resolver(catalog, res_opts);
    try {
        return resolver.resolve(manifest);
    } catch (const std::exception& e) {
        throw BuildDispatchError(
            BuildDispatchError::Kind::Resolve,
            std::string("Failed to resolve build requirements: ") + e.what());
    }
}

yv::installer::InstallReport BuildDispatch::install_build_requirements(
    const yv::resolver::ResolutionGraph& graph,
    const fs::path& build_venv,
    const fs::path& build_python,
    yv::types::BuildStack& build_stack) {
    if (graph.empty()) {
        return {};
    }
    if (!config_.client || !config_.cache) {
        throw BuildDispatchError(
            BuildDispatchError::Kind::Install,
            "Cannot install build requirements without RegistryClient and Cache");
    }

    auto db = make_distribution_database();
    auto dist_res = graph.to_dist_resolution();
    auto layout = make_build_venv_layout(build_venv, build_python, config_.interpreter);
    auto site_packages = yv::installer::SitePackages::from_site_packages_dir(layout.scheme.purelib);

    auto plan = yv::installer::Planner::build(
        dist_res,
        site_packages,
        yv::configuration::Reinstall::none(),
        config_.build_options,
        config_.cache,
        config_.hash_strategy);

    if (plan.no_changes()) {
        return {};
    }

    std::vector<std::pair<yv::dist::Dist, std::string>> to_prepare;
    for (const auto& dist : plan.remote) {
        std::string pkg_name = dist.name().value_or("");
        auto id = dist.distribution_id(pkg_name);
        if (build_stack.contains(id)) {
            throw BuildDispatchError(
                BuildDispatchError::Kind::CyclicBuildDependency,
                "Cyclic build dependency detected while preparing `" + pkg_name + "`");
        }
        to_prepare.emplace_back(dist, pkg_name);
    }

    if (!to_prepare.empty()) {
        auto prepared = db->get_or_build_wheels_batch(
            to_prepare, yv::dist::HashPolicy::None, config_.concurrency);
        for (std::size_t i = 0; i < prepared.size(); ++i) {
            auto& [pkg_name, outcome] = prepared[i];
            if (auto* err = std::get_if<yv::dist::DistError>(&outcome)) {
                throw BuildDispatchError(
                    BuildDispatchError::Kind::Prepare,
                    "Failed to prepare build dependency `" + pkg_name + "`: " + err->what());
            }
            const auto& local = std::get<yv::dist::LocalWheel>(outcome);
            std::error_code ec;
            fs::path wheel_path = (!local.target.empty() && fs::exists(local.target, ec))
                                      ? local.target
                                      : local.wheel_file.value_or(local.target);
            yv::Version ver = local.version().value_or(
                to_prepare[i].first.version().value_or(yv::Version({0})));
            plan.cached.push_back(yv::dist::CachedDist::registry(
                pkg_name, ver, wheel_path, local.hashes, local.cache_info));
        }
        plan.remote.clear();
    }

    plan.extraneous.clear();

    yv::installer::InstallConfig inst_cfg;
    inst_cfg.link_mode = config_.link_mode;
    inst_cfg.generate_scripts = true;
    inst_cfg.compile_bytecode = false;
    inst_cfg.installer_name = "yv";
    inst_cfg.num_threads = config_.concurrency;

    yv::installer::Installer installer(layout, inst_cfg);
    auto report = installer.execute(plan);
    if (!report.ok()) {
        std::ostringstream oss;
        oss << "Failed to install build dependencies:";
        for (const auto& e : report.errors) {
            oss << " " << e << ";";
        }
        throw BuildDispatchError(BuildDispatchError::Kind::Install, oss.str());
    }
    return report;
}

yv::build_frontend::InstallBuildRequiresFn BuildDispatch::make_install_requires_hook(
    std::shared_ptr<yv::types::BuildStack> build_stack) {
    if (!build_stack) {
        build_stack = std::make_shared<yv::types::BuildStack>();
    }
    return [this, build_stack](const yv::build_frontend::InstallBuildRequiresInput& input)
        -> std::string {
        if (input.requirements.empty()) {
            return {};
        }
        if (!config_.client || !config_.cache) {
            return {};
        }
        try {
            auto graph = resolve_build_requirements(input.requirements, *build_stack);
            fs::path venv_dir = input.build_venv.value_or(
                input.python_executable.parent_path().parent_path());
            install_build_requirements(graph, venv_dir, input.python_executable, *build_stack);
            return {};
        } catch (const std::exception& e) {
            return e.what();
        }
    };
}

std::variant<std::unique_ptr<yv::build_frontend::SourceBuild>, BuildDispatchError>
BuildDispatch::setup_build(
    const fs::path& source_dir,
    bool /*editable*/,
    std::optional<yv::build_frontend::BuildBackendConfig> config_override,
    std::shared_ptr<yv::types::BuildStack> build_stack) {
    std::error_code ec;
    if (!fs::exists(source_dir, ec)) {
        return BuildDispatchError(
            BuildDispatchError::Kind::InvalidSource,
            "Source directory does not exist: `" + source_dir.string() + "`");
    }

    if (!build_stack) {
        build_stack = std::make_shared<yv::types::BuildStack>();
    }

    auto sb = std::make_unique<yv::build_frontend::SourceBuild>();
    auto opts = make_frontend_options();
    auto hook = make_install_requires_hook(build_stack);

    auto res = sb->setup(source_dir, std::move(opts), std::move(hook), std::move(config_override));
    if (auto* err = std::get_if<yv::build_frontend::BuildFrontendError>(&res)) {
        return BuildDispatchError(BuildDispatchError::Kind::BuildFrontend, err->what());
    }
    return sb;
}

std::variant<yv::build_frontend::BuildArtifact, BuildDispatchError>
BuildDispatch::build_wheel_artifact(
    const fs::path& source_dir,
    const fs::path& output_dir,
    bool editable,
    std::optional<yv::build_frontend::BuildBackendConfig> config_override,
    std::shared_ptr<yv::types::BuildStack> build_stack) {
    if (!build_stack) {
        build_stack = std::make_shared<yv::types::BuildStack>();
    }
    auto dist_id = yv::dist::DistributionId::for_local_path(
        yv::dist::PackageId(source_dir.filename().string(), "0.0.0"),
        source_dir.lexically_normal().string());
    if (!build_stack->push(dist_id)) {
        return BuildDispatchError(
            BuildDispatchError::Kind::CyclicBuildDependency,
            "Cyclic build dependency for source `" + source_dir.string() + "`");
    }

    struct StackPopGuard {
        std::shared_ptr<yv::types::BuildStack> stack;
        yv::dist::DistributionId id;
        ~StackPopGuard() {
            if (stack) stack->pop(id);
        }
    } guard{build_stack, dist_id};

    auto sb_res = setup_build(source_dir, editable, std::move(config_override), build_stack);
    if (auto* err = std::get_if<BuildDispatchError>(&sb_res)) {
        return *err;
    }
    auto& sb = *std::get<std::unique_ptr<yv::build_frontend::SourceBuild>>(sb_res);

    fs::create_directories(output_dir);
    auto build_res = editable ? sb.build_editable(output_dir) : sb.build_wheel(output_dir);
    if (auto* err = std::get_if<yv::build_frontend::BuildFrontendError>(&build_res)) {
        return BuildDispatchError(BuildDispatchError::Kind::BuildFrontend, err->what());
    }
    return std::get<yv::build_frontend::BuildArtifact>(build_res);
}

std::variant<yv::build_frontend::BuildArtifact, BuildDispatchError>
BuildDispatch::build_sdist_artifact(
    const fs::path& source_dir,
    const fs::path& output_dir,
    std::optional<yv::build_frontend::BuildBackendConfig> config_override,
    std::shared_ptr<yv::types::BuildStack> build_stack) {
    auto sb_res = setup_build(source_dir, false, std::move(config_override), std::move(build_stack));
    if (auto* err = std::get_if<BuildDispatchError>(&sb_res)) {
        return *err;
    }
    auto& sb = *std::get<std::unique_ptr<yv::build_frontend::SourceBuild>>(sb_res);

    fs::create_directories(output_dir);
    auto build_res = sb.build_sdist(output_dir);
    if (auto* err = std::get_if<yv::build_frontend::BuildFrontendError>(&build_res)) {
        return BuildDispatchError(BuildDispatchError::Kind::BuildFrontend, err->what());
    }
    return std::get<yv::build_frontend::BuildArtifact>(build_res);
}

std::variant<yv::build_frontend::BuildArtifact, BuildDispatchError>
BuildDispatch::prepare_metadata_artifact(
    const fs::path& source_dir,
    const fs::path& metadata_dir,
    bool editable,
    std::optional<yv::build_frontend::BuildBackendConfig> config_override,
    std::shared_ptr<yv::types::BuildStack> build_stack) {
    auto sb_res = setup_build(source_dir, editable, std::move(config_override), std::move(build_stack));
    if (auto* err = std::get_if<BuildDispatchError>(&sb_res)) {
        return *err;
    }
    auto& sb = *std::get<std::unique_ptr<yv::build_frontend::SourceBuild>>(sb_res);

    fs::create_directories(metadata_dir);
    auto meta_res = editable ? sb.prepare_metadata_for_build_editable(metadata_dir)
                             : sb.prepare_metadata_for_build_wheel(metadata_dir);
    if (auto* err = std::get_if<yv::build_frontend::BuildFrontendError>(&meta_res)) {
        return BuildDispatchError(BuildDispatchError::Kind::BuildFrontend, err->what());
    }
    return std::get<yv::build_frontend::BuildArtifact>(meta_res);
}

bool BuildDispatch::setup(const std::string& source_dir, const std::string& wheel_dir) {
    source_dir_ = source_dir;
    wheel_dir_ = wheel_dir;
    temp_dir_ = (fs::path(wheel_dir) / "build-tmp").string();
    std::error_code ec;
    fs::create_directories(temp_dir_, ec);
    fs::create_directories(wheel_dir_, ec);
    return !ec;
}

bool BuildDispatch::build_wheel(const std::string& source_dir,
                                const std::string& output_dir,
                                const std::string& backend) {
    std::optional<yv::build_frontend::BuildBackendConfig> cfg_override;
    if (!backend.empty()) {
        yv::build_frontend::BuildBackendConfig cfg;
        cfg.build_backend = backend;
        cfg_override = std::move(cfg);
    }
    auto res = build_wheel_artifact(source_dir, output_dir, false, std::move(cfg_override));
    return std::holds_alternative<yv::build_frontend::BuildArtifact>(res);
}

bool BuildDispatch::build_sdist(const std::string& source_dir, const std::string& output_dir) {
    auto res = build_sdist_artifact(source_dir, output_dir);
    return std::holds_alternative<yv::build_frontend::BuildArtifact>(res);
}

std::string BuildDispatch::build_env_path() const { return temp_dir_; }

} // namespace yv::dispatch
