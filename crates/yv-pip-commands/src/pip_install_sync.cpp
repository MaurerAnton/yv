// yv-pip-commands: реализация `yv pip compile`, `sync`, `install`, `uninstall`.

#include "yv/pip_commands.hpp"
#include "pip_env.hpp"

#include "yv/cache.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/dispatch.hpp"
#include "yv/fs.hpp"
#include "yv/install_operations.hpp"
#include "yv/install_wheel.hpp"
#include "yv/installer.hpp"
#include "yv/lock.hpp"
#include "yv/requirements.hpp"
#include "yv/resolve_operations.hpp"
#include "yv/workspace.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <ostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace yv::pip_cmd {

namespace fs = std::filesystem;

namespace {

/// Загрузить требования из файла (`requirements.txt`, `pyproject.toml`, `-` stdin) или строки.
void load_requirement_source(const std::string& src,
                             const fs::path& base_dir,
                             bool all_extras,
                             const std::vector<std::string>& extras,
                             yv::resolver::Manifest& manifest,
                             std::map<std::string, fs::path>& local_packages) {
    if (src == "-") {
        std::ostringstream ss;
        ss << std::cin.rdbuf();
        auto spec = yv::requirements::RequirementsSpecification::from_requirements_txt(ss.str());
        for (const auto& entry : spec.requirements) {
            if (!entry.raw.empty()) {
                auto req = yv::Requirement::parse(entry.raw);
                manifest.requirements.emplace_back(std::move(req), yv::dist::RequirementSource{}, entry.raw);
            }
        }
        return;
    }

    fs::path p(src);
    std::error_code ec;
    fs::path resolved_path = p.is_absolute() ? p : (base_dir / p);
    if (fs::is_regular_file(resolved_path, ec)) {
        if (resolved_path.filename() == "pyproject.toml") {
            auto py = yv::workspace::PyProjectToml::from_path(resolved_path);
            if (py.project.has_value()) {
                for (const auto& d : py.project->dependencies) {
                    auto req = yv::Requirement::parse(d);
                    manifest.requirements.emplace_back(std::move(req), yv::dist::RequirementSource{}, d);
                }
                for (const auto& [ex_name, deps] : py.project->optional_dependencies) {
                    bool include = all_extras ||
                                   std::find(extras.begin(), extras.end(), ex_name.as_str()) != extras.end();
                    if (!include) continue;
                    for (const auto& d : deps) {
                        auto req = yv::Requirement::parse(d);
                        manifest.requirements.emplace_back(std::move(req), yv::dist::RequirementSource{}, d);
                    }
                }
            }
            return;
        }
        auto spec = yv::requirements::RequirementsSpecification::from_file(resolved_path);
        for (const auto& entry : spec.requirements) {
            if (!entry.raw.empty()) {
                auto req = yv::Requirement::parse(entry.raw);
                manifest.requirements.emplace_back(std::move(req), yv::dist::RequirementSource{}, entry.raw);
            }
        }
        for (const auto& c : spec.constraints) {
            if (!c.raw.empty()) {
                manifest.constraints.emplace_back(yv::Requirement::parse(c.raw));
            }
        }
        return;
    }

    // Локальный каталог проекта (например `.` или `./my-pkg`) или локальный `.whl` файл.
    if (fs::is_directory(resolved_path, ec) && fs::exists(resolved_path / "pyproject.toml", ec)) {
        auto py = yv::workspace::PyProjectToml::from_path(resolved_path / "pyproject.toml");
        if (py.project.has_value()) {
            const std::string pkg_name = py.project->name.normalized();
            local_packages[pkg_name] = resolved_path;
            manifest.requirements.emplace_back(
                yv::Requirement::parse(pkg_name), yv::dist::RequirementSource{}, pkg_name);
            return;
        }
    }

    // Обычная строка требования PEP 508.
    auto req = yv::Requirement::parse(src);
    manifest.requirements.emplace_back(std::move(req), yv::dist::RequirementSource{}, src);
}

/// Загрузить ограничения (`-c`) и переопределения (`--override`) из `GlobalArgs::resolver`.
void apply_resolver_files(const yv::cli::ResolverArgs& r,
                          const fs::path& base_dir,
                          yv::resolver::Manifest& manifest) {
    for (const auto& cf : r.constraints) {
        fs::path p = cf.is_absolute() ? cf : (base_dir / cf);
        auto spec = yv::requirements::RequirementsSpecification::from_file(p);
        for (const auto& entry : spec.requirements) {
            if (!entry.raw.empty()) {
                manifest.constraints.emplace_back(yv::Requirement::parse(entry.raw));
            }
        }
    }
    for (const auto& ov : r.overrides) {
        fs::path p = ov.is_absolute() ? ov : (base_dir / ov);
        auto spec = yv::requirements::RequirementsSpecification::from_file(p);
        for (const auto& entry : spec.requirements) {
            if (!entry.raw.empty()) {
                manifest.overrides.emplace_back(yv::Requirement::parse(entry.raw));
            }
        }
    }
    for (const auto& ex : r.excludes) {
        if (auto pkg = yv::PackageName::try_parse(ex)) {
            manifest.excludes.insert(*pkg);
        }
    }
}

/// Преобразовать `ResolutionGraph` в `yv::dist::Resolution`.
yv::dist::Resolution resolution_from_graph(const yv::resolver::ResolutionGraph& graph) {
    yv::dist::Resolution res;
    for (const auto& node : graph.nodes()) {
        if (!node.package.is_package() || !node.dist.has_value()) continue;
        res.add_dist(node.dist->dist());
    }
    return res;
}

/// Отформатировать `ResolutionGraph` в формат `requirements.txt` (с заголовком, хешами и `# via`).
std::string format_compiled_requirements(
    const yv::cli::PipCompileArgs& args,
    const yv::cli::GlobalArgs& global,
    const yv::resolve_ops::ResolveOutcome& outcome) {
    std::ostringstream oss;
    oss << "# This file was autogenerated by yv via the following command:\n"
        << "#    yv pip compile";
    for (const auto& s : args.src) oss << " " << s;
    oss << "\n";

    if (args.emit_index_url && global.index.index_url.has_value()) {
        oss << "--index-url " << *global.index.index_url << "\n";
        for (const auto& ex : global.index.extra_index_url) {
            oss << "--extra-index-url " << ex << "\n";
        }
    }
    if (args.emit_find_links) {
        for (const auto& fl : global.index.find_links) {
            oss << "--find-links " << fl << "\n";
        }
    }

    // Собираем уникальные (name, version) с обратными зависимостями и хешами.
    struct PinRow {
        std::string name;
        std::string version;
        std::vector<std::string> hashes;
        std::set<std::string> via;
    };
    std::map<std::string, PinRow> rows;

    for (const auto& node : outcome.graph.nodes()) {
        if (!node.package.is_package()) continue;
        const std::string name = node.package.as_package().name.normalized();
        const std::string ver = node.version.to_string();
        auto& row = rows[name + "==" + ver];
        row.name = name;
        row.version = ver;
        for (const auto& h : node.hashes) {
            if (std::find(row.hashes.begin(), row.hashes.end(), h) == row.hashes.end()) {
                row.hashes.push_back(h);
            }
        }
    }
    for (const auto& edge : outcome.graph.edges()) {
        if (!edge.to_package.is_package()) continue;
        const std::string to_key =
            edge.to_package.as_package().name.normalized() + "==" + edge.to_version.to_string();
        if (auto it = rows.find(to_key); it != rows.end()) {
            if (edge.from_package.is_root()) {
                it->second.via.insert("-r");
            } else if (edge.from_package.is_package()) {
                it->second.via.insert(edge.from_package.as_package().name.normalized());
            }
        }
    }

    for (const auto& [_, row] : rows) {
        oss << row.name << "==" << row.version;
        if (args.generate_hashes && !row.hashes.empty()) {
            for (const auto& h : row.hashes) {
                oss << " \\\n    --hash=" << h;
            }
        }
        oss << "\n";
        if (!row.via.empty()) {
            if (row.via.size() == 1) {
                const std::string& src = *row.via.begin();
                oss << "    # via " << (src == "-r" ? "(input)" : src) << "\n";
            } else {
                oss << "    # via\n";
                for (const auto& src : row.via) {
                    oss << "    #   " << (src == "-r" ? "(input)" : src) << "\n";
                }
            }
        }
    }
    return oss.str();
}

} // namespace

yv::command_support::ExitStatus pip_compile(
    const yv::cli::PipCompileArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        if (args.src.empty()) {
            err << "error: Provide at least one input file or requirement\n";
            return yv::command_support::ExitStatus::Failure;
        }

        const fs::path work_dir = detail::effective_dir(global, cwd);
        auto env = detail::discover_pip_environment(std::nullopt, /*allow_system=*/true, work_dir);
        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);

        yv::client::RegistryClientBuilder cb;
        cb.offline(global.offline);
        auto client = cb.build();

        const auto index_locations = detail::build_index_locations(global.index);
        const auto build_opts = detail::build_options_from_cli(global.resolver);

        yv::dispatch::BuildDispatchConfig dcfg;
        dcfg.client = client.get();
        dcfg.cache = &cache;
        dcfg.interpreter = env.interpreter;
        dcfg.python_executable = env.interpreter.sys_executable;
        dcfg.index_locations = index_locations;
        dcfg.build_options = build_opts;
        dcfg.offline = global.offline;
        if (global.resolver.no_build_isolation) {
            dcfg.build_isolation = yv::types::BuildIsolation::shared();
        }
        yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
        auto db = dispatch.make_distribution_database();

        yv::resolve_ops::ResolveRequest rreq;
        rreq.index_locations = index_locations;
        rreq.build_options = build_opts;
        rreq.interpreter = env.interpreter;
        rreq.offline = global.offline;
        rreq.resolver_options.universal = false;
        rreq.resolver_options.no_deps = args.no_deps || global.installer.no_deps;
        rreq.resolver_options.resolution_mode = detail::convert_resolution_mode(global.resolver.resolution);
        rreq.resolver_options.prerelease_mode = detail::convert_prerelease_mode(global.resolver.prerelease);
        rreq.resolver_options.marker_env = env.interpreter.markers();
        if (global.resolver.exclude_newer.has_value() && !global.resolver.exclude_newer->empty()) {
            rreq.resolver_options.exclude_newer =
                yv::dist::ExcludeNewer::parse(*global.resolver.exclude_newer);
        }

        for (const auto& s : args.src) {
            load_requirement_source(
                s, work_dir, args.all_extras, args.extra, rreq.manifest, rreq.local_packages);
        }
        apply_resolver_files(global.resolver, work_dir, rreq.manifest);

        auto outcome = yv::resolve_ops::resolve(rreq, *db, printer, err);

        std::string rendered;
        if (args.format == yv::cli::PipCompileFormat::Pylock) {
            yv::lock::Lock lock;
            for (const auto& node : outcome.graph.nodes()) {
                if (!node.package.is_package()) continue;
                yv::lock::Package pkg;
                pkg.name = node.package.as_package().name.normalized();
                pkg.version = node.version.to_string();
                lock.packages.push_back(std::move(pkg));
            }
            rendered = yv::lock::export_pylock_toml(lock);
        } else {
            rendered = format_compiled_requirements(args, global, outcome);
        }

        if (args.output_file.has_value() && !args.output_file->empty() && *args.output_file != "-") {
            fs::path out_path(*args.output_file);
            if (!out_path.is_absolute()) out_path = work_dir / out_path;
            yv::fs_util::write_atomic(out_path, rendered);
        } else {
            out << rendered;
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus pip_sync(
    const yv::cli::PipSyncArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        if (args.src.empty()) {
            err << "error: Provide at least one requirements file to sync\n";
            return yv::command_support::ExitStatus::Failure;
        }

        const fs::path work_dir = detail::effective_dir(global, cwd);
        auto env = detail::discover_pip_environment(std::nullopt, /*allow_system=*/false, work_dir);
        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);

        yv::client::RegistryClientBuilder cb;
        cb.offline(global.offline);
        auto client = cb.build();

        const auto index_locations = detail::build_index_locations(global.index);
        const auto build_opts = detail::build_options_from_cli(global.resolver);

        yv::dispatch::BuildDispatchConfig dcfg;
        dcfg.client = client.get();
        dcfg.cache = &cache;
        dcfg.interpreter = env.interpreter;
        dcfg.python_executable = env.interpreter.sys_executable;
        dcfg.index_locations = index_locations;
        dcfg.build_options = build_opts;
        dcfg.offline = global.offline;
        yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
        auto db = dispatch.make_distribution_database();

        yv::resolve_ops::ResolveRequest rreq;
        rreq.index_locations = index_locations;
        rreq.build_options = build_opts;
        rreq.interpreter = env.interpreter;
        rreq.offline = global.offline;
        rreq.resolver_options.universal = false;
        rreq.resolver_options.marker_env = env.interpreter.markers();

        for (const auto& f : args.src) {
            fs::path p = f.is_absolute() ? f : (work_dir / f);
            auto spec = yv::requirements::RequirementsSpecification::from_file(p);
            for (const auto& entry : spec.requirements) {
                if (args.require_hashes && entry.hashes.empty()) {
                    err << "error: Missing `--hash` for requirement `" << entry.raw
                        << "` with `--require-hashes`\n";
                    return yv::command_support::ExitStatus::Failure;
                }
                if (!entry.raw.empty()) {
                    auto req = yv::Requirement::parse(entry.raw);
                    rreq.manifest.requirements.emplace_back(
                        std::move(req), yv::dist::RequirementSource{}, entry.raw);
                }
            }
        }

        if (rreq.manifest.requirements.empty() && !args.allow_empty_requirements) {
            err << "error: Requirements file is empty (pass `--allow-empty-requirements` to clear environment)\n";
            return yv::command_support::ExitStatus::Failure;
        }

        yv::dist::Resolution target_res;
        if (!rreq.manifest.requirements.empty()) {
            auto resolved = yv::resolve_ops::resolve(rreq, *db, printer, err);
            target_res = resolution_from_graph(resolved.graph);
        }

        yv::install_ops::InstallRequest ireq;
        ireq.resolution = std::move(target_res);
        ireq.modifications = yv::install_ops::Modifications::Exact;
        ireq.reinstall = (args.reinstall || global.installer.reinstall)
                             ? yv::configuration::Reinstall::all()
                             : yv::configuration::Reinstall::none();
        ireq.build_options = build_opts;
        ireq.link_mode = detail::convert_link_mode(global.installer.link_mode);
        ireq.compile_bytecode = global.installer.compile_bytecode;
        ireq.dry_run = args.dry_run;

        auto sp = env.site_packages();
        auto iout = yv::install_ops::install(ireq, *db, sp, env.layout, cache, printer, err);
        if (args.format == yv::cli::SyncFormat::Json) {
            out << yv::install_ops::format_install_report_json(iout) << "\n";
        }
        return iout.report.ok() ? yv::command_support::ExitStatus::Success
                                : yv::command_support::ExitStatus::Failure;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus pip_install(
    const yv::cli::PipInstallArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        if (args.packages.empty() && args.requirements.empty() && args.editable.empty()) {
            err << "error: Provide at least one package, `-r <file>`, or `-e <path>` to install\n";
            return yv::command_support::ExitStatus::Failure;
        }

        const fs::path work_dir = detail::effective_dir(global, cwd);
        std::optional<std::string> py_opt =
            !args.python.empty() ? std::optional<std::string>(args.python[0]) : std::nullopt;
        auto env = detail::discover_pip_environment(py_opt, args.system, work_dir);
        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);

        yv::client::RegistryClientBuilder cb;
        cb.offline(global.offline);
        auto client = cb.build();

        const auto index_locations = detail::build_index_locations(global.index);
        const auto build_opts = detail::build_options_from_cli(global.resolver);

        yv::dispatch::BuildDispatchConfig dcfg;
        dcfg.client = client.get();
        dcfg.cache = &cache;
        dcfg.interpreter = env.interpreter;
        dcfg.python_executable = env.interpreter.sys_executable;
        dcfg.index_locations = index_locations;
        dcfg.build_options = build_opts;
        dcfg.offline = global.offline;
        if (global.resolver.no_build_isolation) {
            dcfg.build_isolation = yv::types::BuildIsolation::shared();
        }
        yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
        auto db = dispatch.make_distribution_database();

        // Прямая установка локальных `.whl` файлов без обращения к сети!
        std::vector<fs::path> direct_wheels;
        std::vector<std::string> remote_specs;
        std::error_code ec;
        for (const auto& spec : args.packages) {
            fs::path p(spec);
            fs::path full = p.is_absolute() ? p : (work_dir / p);
            if (spec.ends_with(".whl") && fs::is_regular_file(full, ec)) {
                direct_wheels.push_back(full);
            } else {
                remote_specs.push_back(spec);
            }
        }

        if (!direct_wheels.empty()) {
            yv::install::WheelInstaller wi;
            for (const auto& whl : direct_wheels) {
                if (args.dry_run) {
                    if (printer.stderr_enabled()) {
                        err << "Would install " << whl.filename().string() << "\n";
                    }
                    continue;
                }
                if (!wi.install(whl.string(), env.root.string(), true, global.installer.compile_bytecode)) {
                    err << "error: Failed to install local wheel `" << whl.string() << "`\n";
                    return yv::command_support::ExitStatus::Failure;
                }
                if (printer.stderr_enabled()) {
                    err << "Installed " << whl.filename().string() << "\n";
                }
            }
            if (remote_specs.empty() && args.requirements.empty() && args.editable.empty()) {
                return yv::command_support::ExitStatus::Success;
            }
        }

        yv::resolve_ops::ResolveRequest rreq;
        rreq.index_locations = index_locations;
        rreq.build_options = build_opts;
        rreq.interpreter = env.interpreter;
        rreq.offline = global.offline;
        rreq.resolver_options.universal = false;
        rreq.resolver_options.no_deps = args.no_deps || global.installer.no_deps;
        rreq.resolver_options.resolution_mode = detail::convert_resolution_mode(global.resolver.resolution);
        rreq.resolver_options.prerelease_mode = detail::convert_prerelease_mode(global.resolver.prerelease);
        rreq.resolver_options.marker_env = env.interpreter.markers();
        if (global.resolver.exclude_newer.has_value() && !global.resolver.exclude_newer->empty()) {
            rreq.resolver_options.exclude_newer =
                yv::dist::ExcludeNewer::parse(*global.resolver.exclude_newer);
        }

        for (const auto& s : remote_specs) {
            load_requirement_source(s, work_dir, false, {}, rreq.manifest, rreq.local_packages);
        }
        for (const auto& rf : args.requirements) {
            load_requirement_source(rf.string(), work_dir, false, {}, rreq.manifest, rreq.local_packages);
        }
        for (const auto& ed : args.editable) {
            load_requirement_source(ed.string(), work_dir, false, {}, rreq.manifest, rreq.local_packages);
        }
        apply_resolver_files(global.resolver, work_dir, rreq.manifest);

        auto resolved = yv::resolve_ops::resolve(rreq, *db, printer, err);

        yv::install_ops::InstallRequest ireq;
        ireq.resolution = resolution_from_graph(resolved.graph);
        ireq.modifications = yv::install_ops::Modifications::Sufficient;
        ireq.reinstall = (args.reinstall || args.force_reinstall || global.installer.reinstall)
                             ? yv::configuration::Reinstall::all()
                             : yv::configuration::Reinstall::none();
        ireq.build_options = build_opts;
        ireq.link_mode = detail::convert_link_mode(global.installer.link_mode);
        ireq.compile_bytecode = global.installer.compile_bytecode;
        ireq.dry_run = args.dry_run;

        auto sp = env.site_packages();
        auto iout = yv::install_ops::install(ireq, *db, sp, env.layout, cache, printer, err);
        return iout.report.ok() ? yv::command_support::ExitStatus::Success
                                : yv::command_support::ExitStatus::Failure;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus pip_uninstall(
    const yv::cli::PipUninstallArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        if (args.packages.empty() && args.requirements.empty()) {
            err << "error: Provide at least one package or `-r <file>` to uninstall\n";
            return yv::command_support::ExitStatus::Failure;
        }

        const fs::path work_dir = detail::effective_dir(global, cwd);
        auto env = detail::discover_pip_environment(std::nullopt, args.system, work_dir);
        auto sp = env.site_packages();

        std::vector<std::string> targets = args.packages;
        for (const auto& rf : args.requirements) {
            fs::path p = rf.is_absolute() ? rf : (work_dir / rf);
            auto spec = yv::requirements::RequirementsSpecification::from_file(p);
            for (const auto& entry : spec.requirements) {
                if (!entry.name.empty()) targets.push_back(entry.name);
            }
        }

        std::size_t removed_count = 0;
        std::vector<std::pair<std::string, std::string>> removed_pkgs;

        for (const auto& raw_name : targets) {
            auto pkg_name = yv::PackageName::parse(raw_name);
            auto installed = sp.get_packages(pkg_name);
            if (installed.empty()) {
                if (printer.stderr_enabled()) {
                    err << "warning: Skipping `" << raw_name << "` as it is not installed\n";
                }
                continue;
            }
            for (const auto& dist : installed) {
                const fs::path p = dist.path();
                if (p.extension() == ".dist-info") {
                    (void)yv::install::uninstall_wheel(p, env.layout.os_name);
                } else if (p.extension() == ".egg-info" || p.extension() == ".egg") {
                    (void)yv::install::uninstall_egg(p);
                } else if (p.extension() == ".pth") {
                    (void)yv::install::uninstall_legacy_editable(p);
                } else {
                    std::error_code ec;
                    fs::remove_all(p, ec);
                }
                ++removed_count;
                removed_pkgs.emplace_back(dist.name(), dist.version().to_string());
            }
        }

        if (removed_count > 0) {
            printer.print_uninstalled(removed_count, err);
            for (const auto& [name, ver] : removed_pkgs) {
                printer.print_package_removed(name, ver, err);
            }
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

} // namespace yv::pip_cmd
