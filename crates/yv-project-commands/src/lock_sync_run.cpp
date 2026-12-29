// yv-project-commands: реализация `yv lock`, `yv sync`, `yv run`.

#include "yv/project_commands.hpp"
#include "project_common.hpp"

#include "yv/cache.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/dispatch.hpp"
#include "yv/environment_operations.hpp"
#include "yv/fs.hpp"
#include "yv/install_operations.hpp"
#include "yv/lock.hpp"
#include "yv/lock_operations.hpp"
#include "yv/requirements.hpp"
#include "yv/resolve_operations.hpp"
#include "yv/scripts.hpp"
#include "yv/unix.hpp"
#include "yv/workspace.hpp"

#include <cstdlib>
#include <filesystem>
#include <ostream>
#include <set>
#include <string>
#include <vector>

namespace yv::project_cmd {

namespace fs = std::filesystem;

namespace {

/// Преобразовать `ResolutionGraph` в `yv::dist::Resolution`.
yv::dist::Resolution resolution_from_graph(const yv::resolver::ResolutionGraph& graph) {
    yv::dist::Resolution res;
    for (const auto& node : graph.nodes()) {
        if (!node.package.is_package() || !node.dist.has_value()) continue;
        res.add_dist(node.dist->dist());
    }
    return res;
}

/// Загрузить `LockRequest` из флагов CLI.
yv::lock_ops::LockRequest make_lock_request(
    yv::lock_ops::LockMode mode,
    const yv::cli::GlobalArgs& global,
    const yv::workspace::Workspace* ws,
    const yv::python::Interpreter& interp,
    bool upgrade_all,
    const std::vector<std::string>& upgrade_packages,
    yv::cli::ResolutionMode res_mode,
    yv::cli::PrereleaseMode pre_mode,
    const std::optional<std::string>& exclude_newer) {
    yv::lock_ops::LockRequest lreq;
    lreq.mode = mode;
    lreq.index_locations = detail::build_index_locations(global.index, ws);
    lreq.build_options = detail::build_options_from_cli(global.resolver);
    lreq.interpreter = interp;
    lreq.upgrade_all = upgrade_all || global.resolver.upgrade;
    for (const auto& up : upgrade_packages) {
        if (auto pn = yv::PackageName::try_parse(up)) lreq.upgrade_packages.insert(*pn);
    }
    for (const auto& up : global.resolver.upgrade_package) {
        if (auto pn = yv::PackageName::try_parse(up)) lreq.upgrade_packages.insert(*pn);
    }
    lreq.offline = global.offline;
    lreq.resolver_options.universal = true;
    lreq.resolver_options.resolution_mode = detail::convert_resolution_mode(res_mode);
    lreq.resolver_options.prerelease_mode = detail::convert_prerelease_mode(pre_mode);
    lreq.resolver_options.marker_env = interp.markers();
    const auto& en = exclude_newer.has_value() ? exclude_newer : global.resolver.exclude_newer;
    if (en.has_value() && !en->empty()) {
        lreq.resolver_options.exclude_newer = yv::dist::ExcludeNewer::parse(*en);
    }
    return lreq;
}

} // namespace

yv::command_support::ExitStatus project_lock(
    const yv::cli::LockArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_project_dir(global, cwd);
        std::optional<fs::path> script_opt;
        if (!args.script.empty()) {
            script_opt = args.script[0].is_absolute() ? args.script[0] : (work_dir / args.script[0]);
        }

        auto target = yv::lock_ops::discover_lock_target(work_dir, script_opt);
        if (args.output_file.has_value() && !args.output_file->empty()) {
            target.lock_path = args.output_file->is_absolute() ? *args.output_file
                                                               : (work_dir / *args.output_file);
        }

        if (args.check_exists) {
            if (!fs::exists(target.lock_path)) {
                err << "error: Lockfile `" << target.lock_path.string() << "` does not exist\n";
                return yv::command_support::ExitStatus::Failure;
            }
            return yv::command_support::ExitStatus::Success;
        }

        yv::lock_ops::LockMode mode = yv::lock_ops::LockMode::Normal;
        if (args.frozen) mode = yv::lock_ops::LockMode::Frozen;
        else if (args.check) mode = yv::lock_ops::LockMode::Check;
        else if (args.locked) mode = yv::lock_ops::LockMode::Locked;
        else if (args.dry_run) mode = yv::lock_ops::LockMode::DryRun;

        auto interp = detail::select_base_interpreter(args.python, target.root_dir);
        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);
        yv::client::RegistryClientBuilder cb;
        cb.offline(global.offline);
        auto client = cb.build();

        const yv::workspace::Workspace* ws_ptr =
            target.workspace.has_value() ? &(*target.workspace) : nullptr;
        auto lreq = make_lock_request(
            mode,
            global,
            ws_ptr,
            interp,
            args.upgrade,
            args.upgrade_package,
            args.resolution,
            args.prerelease,
            args.exclude_newer);

        yv::dispatch::BuildDispatchConfig dcfg;
        dcfg.client = client.get();
        dcfg.cache = &cache;
        dcfg.interpreter = interp;
        dcfg.python_executable = interp.sys_executable;
        dcfg.index_locations = lreq.index_locations;
        dcfg.build_options = lreq.build_options;
        dcfg.offline = global.offline;
        if (global.resolver.no_build_isolation) {
            dcfg.build_isolation = yv::types::BuildIsolation::shared();
        }
        yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
        auto db = dispatch.make_distribution_database();

        (void)yv::lock_ops::lock(target, lreq, *db, printer, err);
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus project_sync(
    const yv::cli::SyncArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_project_dir(global, cwd);
        std::optional<fs::path> script_opt;
        if (!args.script.empty()) {
            script_opt = args.script[0].is_absolute() ? args.script[0] : (work_dir / args.script[0]);
        }

        auto target = yv::lock_ops::discover_lock_target(work_dir, script_opt);
        auto interp = detail::select_base_interpreter(args.python, target.root_dir);
        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);

        yv::client::RegistryClientBuilder cb;
        cb.offline(global.offline);
        auto client = cb.build();

        yv::lock_ops::LockMode mode = yv::lock_ops::LockMode::Normal;
        if (args.frozen) mode = yv::lock_ops::LockMode::Frozen;
        else if (args.locked) mode = yv::lock_ops::LockMode::Locked;
        else if (args.dry_run || args.check) mode = yv::lock_ops::LockMode::DryRun;

        const yv::workspace::Workspace* ws_ptr =
            target.workspace.has_value() ? &(*target.workspace) : nullptr;
        auto lreq = make_lock_request(
            mode,
            global,
            ws_ptr,
            interp,
            args.upgrade,
            {},
            global.resolver.resolution,
            global.resolver.prerelease,
            global.resolver.exclude_newer);

        yv::dispatch::BuildDispatchConfig dcfg;
        dcfg.client = client.get();
        dcfg.cache = &cache;
        dcfg.interpreter = interp;
        dcfg.python_executable = interp.sys_executable;
        dcfg.index_locations = lreq.index_locations;
        dcfg.build_options = lreq.build_options;
        dcfg.offline = global.offline;
        if (global.resolver.no_build_isolation) {
            dcfg.build_isolation = yv::types::BuildIsolation::shared();
        }
        yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
        auto db = dispatch.make_distribution_database();

        auto locked = yv::lock_ops::lock(target, lreq, *db, printer, err);

        // Инициализируем или переиспользуем виртуальное окружение (проекта или скрипта).
        yv::env_ops::PythonEnvironment env;
        if (target.kind == yv::lock_ops::LockTarget::Kind::Script && target.script.has_value()) {
            env = yv::env_ops::get_or_init_script_environment(*target.script, interp, cache);
        } else {
            yv::env_ops::ProjectEnvironmentOptions env_opts;
            env_opts.active = args.active;
            env = yv::env_ops::get_or_init_project_environment(*target.workspace, interp, env_opts);
        }

        yv::env_ops::SyncOptions sopts;
        sopts.target.extras = args.extra;
        sopts.target.all_extras = args.all_extras;
        sopts.target.groups = args.group;
        sopts.target.only_groups = args.only_group;
        sopts.target.no_groups = args.no_group;
        sopts.target.dev = !args.no_dev;
        sopts.target.only_dev = args.only_dev;
        sopts.target.all_groups = args.all_groups;
        sopts.target.no_install_project = args.no_install_project || global.installer.no_install_project;
        sopts.target.no_install_workspace = args.no_install_workspace || global.installer.no_install_workspace;
        // Если текущий проект виртуальный (без build-system) — не пытаемся его собирать как wheel.
        if (target.workspace.has_value() && target.workspace->is_virtual()) {
            sopts.target.no_install_project = true;
        }
        if (target.workspace.has_value() &&
            !target.workspace->pyproject_toml().is_package(/*require_build_system=*/true)) {
            sopts.target.no_install_project = true;
        }

        sopts.modifications = (args.inexact || global.installer.inexact)
                                  ? yv::install_ops::Modifications::Sufficient
                                  : yv::install_ops::Modifications::Exact;
        sopts.reinstall = (args.reinstall || global.installer.reinstall)
                              ? yv::configuration::Reinstall::all()
                              : yv::configuration::Reinstall::none();
        sopts.build_options = lreq.build_options;
        sopts.link_mode = detail::convert_link_mode(global.installer.link_mode);
        sopts.compile_bytecode = global.installer.compile_bytecode;
        sopts.dry_run = args.dry_run || args.check;
        sopts.offline = global.offline;

        auto sync_out = yv::env_ops::sync_environment(
            locked.lock, env, sopts, *db, cache, printer, err);

        if (args.check && !sync_out.no_changes()) {
            err << "error: Environment is out of sync with lockfile\n";
            return yv::command_support::ExitStatus::Failure;
        }
        return sync_out.report.ok() ? yv::command_support::ExitStatus::Success
                                    : yv::command_support::ExitStatus::Failure;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus project_run(
    const yv::cli::RunArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_project_dir(global, cwd);
        auto base_interp = detail::select_base_interpreter(args.python, work_dir);
        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);

        if (args.command.empty()) {
            err << "error: Provide a command or script to run (e.g., `yv run python ...`)\n";
            return yv::command_support::ExitStatus::Failure;
        }

        const std::string target_cmd = args.command[0];
        std::error_code ec;
        fs::path script_cand(target_cmd);
        fs::path full_script = script_cand.is_absolute() ? script_cand : (work_dir / script_cand);
        const bool is_py_script =
            !args.module &&
            (args.script ||
             (fs::is_regular_file(full_script, ec) && full_script.extension() == ".py"));

        // Проверяем PEP 723 метаданные у запускаемого `.py` скрипта.
        std::optional<yv::scripts::Pep723Script> pep723_script;
        if (is_py_script && fs::is_regular_file(full_script, ec)) {
            auto parsed = yv::scripts::Pep723Script::from_path(full_script);
            if (parsed.ok() && parsed.value().has_value()) {
                pep723_script = std::move(*parsed.value());
            }
        }

        // Собираем дополнительные требования `--with` / `--with-requirements`.
        std::vector<std::string> with_reqs = args.with;
        for (const auto& wr : args.with_requirements) {
            fs::path p = wr.is_absolute() ? wr : (work_dir / wr);
            auto spec = yv::requirements::RequirementsSpecification::from_file(p);
            for (const auto& entry : spec.requirements) {
                if (!entry.raw.empty()) with_reqs.push_back(entry.raw);
            }
        }

        std::optional<yv::env_ops::PythonEnvironment> active_env;

        // 1. PEP 723 скрипт — собственное изолированное кэшируемое окружение скрипта!
        if (pep723_script.has_value()) {
            auto senv = yv::env_ops::get_or_init_script_environment(
                *pep723_script, base_interp, cache, args.isolated);
            std::vector<std::string> all_deps = pep723_script->metadata.dependencies;
            all_deps.insert(all_deps.end(), with_reqs.begin(), with_reqs.end());
            if (!all_deps.empty() && !args.no_sync) {
                yv::client::RegistryClientBuilder cb;
                cb.offline(global.offline);
                auto client = cb.build();
                const auto index_locations = detail::build_index_locations(global.index);
                yv::dispatch::BuildDispatchConfig dcfg;
                dcfg.client = client.get();
                dcfg.cache = &cache;
                dcfg.interpreter = senv.interpreter;
                dcfg.python_executable = senv.interpreter.sys_executable;
                dcfg.index_locations = index_locations;
                dcfg.offline = global.offline;
                yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
                auto db = dispatch.make_distribution_database();

                yv::resolve_ops::ResolveRequest rreq;
                rreq.index_locations = index_locations;
                rreq.interpreter = senv.interpreter;
                rreq.offline = global.offline;
                rreq.resolver_options.universal = false;
                rreq.resolver_options.marker_env = senv.interpreter.markers();
                for (const auto& d : all_deps) {
                    auto parsed_req = yv::Requirement::parse(d);
                    rreq.manifest.requirements.emplace_back(
                        std::move(parsed_req), yv::dist::RequirementSource{}, d);
                }
                auto resolved = yv::resolve_ops::resolve(rreq, *db, printer, err);
                yv::install_ops::InstallRequest ireq;
                ireq.resolution = resolution_from_graph(resolved.graph);
                ireq.modifications = yv::install_ops::Modifications::Exact;
                ireq.link_mode = detail::convert_link_mode(global.installer.link_mode);
                auto sp = senv.site_packages();
                (void)yv::install_ops::install(ireq, *db, sp, senv.layout, cache, printer, err);
            }
            active_env = std::move(senv);
        } else if (!with_reqs.empty() && (args.isolated || args.no_project)) {
            // 2. Эфемерное `--with` окружение без проекта.
            auto eenv = yv::env_ops::get_or_init_ephemeral_environment(
                with_reqs, base_interp, cache, args.isolated);
            if (!args.no_sync) {
                yv::client::RegistryClientBuilder cb;
                cb.offline(global.offline);
                auto client = cb.build();
                const auto index_locations = detail::build_index_locations(global.index);
                yv::dispatch::BuildDispatchConfig dcfg;
                dcfg.client = client.get();
                dcfg.cache = &cache;
                dcfg.interpreter = eenv.interpreter;
                dcfg.python_executable = eenv.interpreter.sys_executable;
                dcfg.index_locations = index_locations;
                dcfg.offline = global.offline;
                yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
                auto db = dispatch.make_distribution_database();

                yv::resolve_ops::ResolveRequest rreq;
                rreq.index_locations = index_locations;
                rreq.interpreter = eenv.interpreter;
                rreq.offline = global.offline;
                rreq.resolver_options.universal = false;
                rreq.resolver_options.marker_env = eenv.interpreter.markers();
                for (const auto& d : with_reqs) {
                    auto parsed_req = yv::Requirement::parse(d);
                    rreq.manifest.requirements.emplace_back(
                        std::move(parsed_req), yv::dist::RequirementSource{}, d);
                }
                auto resolved = yv::resolve_ops::resolve(rreq, *db, printer, err);
                yv::install_ops::InstallRequest ireq;
                ireq.resolution = resolution_from_graph(resolved.graph);
                ireq.modifications = yv::install_ops::Modifications::Exact;
                ireq.link_mode = detail::convert_link_mode(global.installer.link_mode);
                auto sp = eenv.site_packages();
                (void)yv::install_ops::install(ireq, *db, sp, eenv.layout, cache, printer, err);
            }
            active_env = std::move(eenv);
        } else if (!args.no_project && !args.isolated) {
            // 3. Проектное окружение (если обнаружен `pyproject.toml`).
            if (auto ws = yv::workspace::Workspace::try_discover(work_dir); ws.has_value()) {
                if (!args.no_sync) {
                    yv::cli::SyncArgs sargs;
                    sargs.locked = args.locked;
                    sargs.frozen = args.frozen;
                    sargs.no_dev = args.no_dev;
                    sargs.only_dev = args.only_dev;
                    sargs.group = args.group;
                    sargs.extra = args.extra;
                    sargs.all_extras = args.all_extras;
                    sargs.inexact = args.inexact;
                    sargs.exact = args.exact;
                    sargs.active = args.active;
                    sargs.python = args.python;
                    auto st = project_sync(sargs, global, cwd, printer, out, err);
                    if (!st.is_success()) return st;
                }
                yv::env_ops::ProjectEnvironmentOptions eopts;
                eopts.active = args.active;
                active_env = yv::env_ops::get_or_init_project_environment(*ws, base_interp, eopts);

                // Если переданы `--with` поверх проекта — доустанавливаем в эфемерный overlay или venv.
                if (!with_reqs.empty()) {
                    auto eenv = yv::env_ops::get_or_init_ephemeral_environment(
                        with_reqs, active_env->interpreter, cache, false);
                    yv::client::RegistryClientBuilder cb;
                    cb.offline(global.offline);
                    auto client = cb.build();
                    const auto index_locations = detail::build_index_locations(global.index, &(*ws));
                    yv::dispatch::BuildDispatchConfig dcfg;
                    dcfg.client = client.get();
                    dcfg.cache = &cache;
                    dcfg.interpreter = eenv.interpreter;
                    dcfg.python_executable = eenv.interpreter.sys_executable;
                    dcfg.index_locations = index_locations;
                    dcfg.offline = global.offline;
                    yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
                    auto db = dispatch.make_distribution_database();

                    yv::resolve_ops::ResolveRequest rreq;
                    rreq.index_locations = index_locations;
                    rreq.interpreter = eenv.interpreter;
                    rreq.offline = global.offline;
                    rreq.resolver_options.universal = false;
                    rreq.resolver_options.marker_env = eenv.interpreter.markers();
                    for (const auto& d : with_reqs) {
                        auto parsed_req = yv::Requirement::parse(d);
                        rreq.manifest.requirements.emplace_back(
                            std::move(parsed_req), yv::dist::RequirementSource{}, d);
                    }
                    auto resolved = yv::resolve_ops::resolve(rreq, *db, printer, err);
                    yv::install_ops::InstallRequest ireq;
                    ireq.resolution = resolution_from_graph(resolved.graph);
                    ireq.modifications = yv::install_ops::Modifications::Sufficient;
                    ireq.link_mode = detail::convert_link_mode(global.installer.link_mode);
                    auto sp = eenv.site_packages();
                    (void)yv::install_ops::install(ireq, *db, sp, eenv.layout, cache, printer, err);
                    // Подключаем site-packages проекта к эфемерному окружению через PYTHONPATH.
                    active_env = std::move(eenv);
                }
            }
        }

        // Формируем argv для запуска дочернего процесса.
        std::vector<std::string> argv;
        const std::string py_exe = active_env.has_value()
                                       ? active_env->interpreter.sys_executable.string()
                                       : base_interp.sys_executable.string();

        if (args.module) {
            argv.push_back(py_exe);
            argv.push_back("-m");
            argv.push_back(target_cmd);
        } else if (is_py_script) {
            argv.push_back(py_exe);
            argv.push_back(full_script.string());
        } else if (target_cmd == "python" || target_cmd == "python3") {
            argv.push_back(py_exe);
        } else if (active_env.has_value() &&
                   fs::exists(active_env->layout.scheme.scripts / target_cmd, ec)) {
            argv.push_back((active_env->layout.scheme.scripts / target_cmd).string());
        } else {
            argv.push_back(target_cmd);
        }

        for (std::size_t i = 1; i < args.command.size(); ++i) {
            argv.push_back(args.command[i]);
        }
        for (const auto& pa : args.passthrough_args) {
            argv.push_back(pa);
        }

        yv::unix_util::SubprocessOptions sopts;
        sopts.cwd = work_dir;
        sopts.capture_stdout = false;
        sopts.capture_stderr = false;
        sopts.env_set = detail::read_env_files(args.env_file, work_dir);
        if (active_env.has_value()) {
            sopts.env_set.emplace_back("VIRTUAL_ENV", active_env->root.string());
            const char* cur_path = std::getenv("PATH");
            std::string new_path = active_env->layout.scheme.scripts.string();
            if (cur_path && *cur_path) {
                new_path += ":";
                new_path += cur_path;
            }
            sopts.env_set.emplace_back("PATH", std::move(new_path));
        }

        auto res = yv::unix_util::run_subprocess(argv, sopts);
        if (res.exec_failed) {
            err << "error: Failed to spawn `" << argv[0] << "`: " << res.error_message << "\n";
            return yv::command_support::ExitStatus::Failure;
        }
        return yv::command_support::ExitStatus::external(
            static_cast<std::uint8_t>(res.exit_code & 0xFF));
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

} // namespace yv::project_cmd
