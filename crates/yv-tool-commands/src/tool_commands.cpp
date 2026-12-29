// yv-tool-commands: реализация `yv tool run|install|upgrade|list|uninstall|dir|update-shell` и `yvx`.

#include "yv/tool_commands.hpp"

#include "yv/cache.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/dirs.hpp"
#include "yv/dispatch.hpp"
#include "yv/environment_operations.hpp"
#include "yv/install_operations.hpp"
#include "yv/install_wheel.hpp"
#include "yv/normalize.hpp"
#include "yv/pep508.hpp"
#include "yv/python_discovery.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/requirements.hpp"
#include "yv/resolve_operations.hpp"
#include "yv/tool.hpp"
#include "yv/unix.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <set>
#include <string>
#include <vector>

namespace yv::tool_cmd {

namespace fs = std::filesystem;

namespace {

/// Построить `IndexLocations` из `GlobalArgs::index`.
yv::dist::IndexLocations build_index_locations(const yv::cli::IndexArgs& idx_args) {
    std::optional<yv::dist::Index> default_idx;
    std::vector<yv::dist::Index> extra_indexes;
    if (!idx_args.no_index) {
        if (idx_args.index_url.has_value() && !idx_args.index_url->empty()) {
            default_idx = yv::dist::Index(yv::dist::IndexUrl::parse(*idx_args.index_url), false, true, false);
        } else if (idx_args.default_index.has_value() && !idx_args.default_index->empty()) {
            default_idx = yv::dist::Index(yv::dist::IndexUrl::parse(*idx_args.default_index), false, true, false);
        } else if (idx_args.index.has_value() && !idx_args.index->empty()) {
            default_idx = yv::dist::Index(yv::dist::IndexUrl::parse(*idx_args.index), false, true, false);
        } else {
            default_idx = yv::dist::Index(yv::dist::IndexUrl::pypi(), false, true, false);
        }
        for (const auto& extra : idx_args.extra_index_url) {
            if (!extra.empty()) {
                extra_indexes.emplace_back(yv::dist::IndexUrl::parse(extra), false, false, false);
            }
        }
    }
    std::vector<yv::dist::IndexUrl> flat;
    for (const auto& fl : idx_args.find_links) {
        if (!fl.empty()) {
            flat.push_back(yv::dist::IndexUrl::parse(fl));
        }
    }
    return yv::dist::IndexLocations(std::move(default_idx), std::move(extra_indexes), std::move(flat), idx_args.no_index);
}

/// Выбрать базовый интерпретатор Python с учётом `--python`.
yv::python::Interpreter select_interpreter(const std::optional<std::string>& req) {
    if (req.has_value() && !req->empty()) {
        fs::path p(*req);
        std::error_code ec;
        if (fs::exists(p, ec)) {
            auto q = yv::python::Interpreter::query(p, yv::python::PythonSource::ProvidedPath);
            if (auto* interp = std::get_if<yv::python::Interpreter>(&q)) {
                return *interp;
            }
        }
        auto parsed = yv::python::PythonRequest::parse(*req);
        auto found = yv::python::ExecutableQuery::from_request(parsed).perform();
        if (auto* interp = std::get_if<yv::python::Interpreter>(&found)) {
            return *interp;
        }
    }
    auto def = yv::python::Interpreter::find_default_python();
    if (!def.has_value()) {
        throw std::runtime_error("No Python interpreter found on the system");
    }
    return *def;
}

/// Разобрать `.env` файл в список пар `(ключ, значение)`.
std::vector<std::pair<std::string, std::string>> parse_env_files(
    const std::vector<fs::path>& env_files,
    const fs::path& cwd) {
    std::vector<std::pair<std::string, std::string>> vars;
    for (const auto& ef : env_files) {
        fs::path p = ef.is_absolute() ? ef : (cwd / ef);
        std::ifstream in(p);
        if (!in.is_open()) {
            throw std::runtime_error("Failed to read env file `" + p.string() + "`");
        }
        std::string line;
        while (std::getline(in, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            std::size_t s = 0;
            while (s < line.size() && (line[s] == ' ' || line[s] == '\t')) ++s;
            if (s >= line.size() || line[s] == '#') continue;
            if (line.compare(s, 7, "export ") == 0) s += 7;
            auto eq = line.find('=', s);
            if (eq == std::string::npos) continue;
            std::string key = line.substr(s, eq - s);
            std::string val = line.substr(eq + 1);
            if (val.size() >= 2 &&
                ((val.front() == '"' && val.back() == '"') ||
                 (val.front() == '\'' && val.back() == '\''))) {
                val = val.substr(1, val.size() - 2);
            }
            vars.emplace_back(std::move(key), std::move(val));
        }
    }
    return vars;
}

/// Игнорировать служебные скрипты виртуального окружения при поиске точек входа инструмента.
bool is_venv_builtin_script(const std::string& filename) {
    return filename == "python" || filename == "python3" ||
           filename.starts_with("python3.") || filename.starts_with("activate") ||
           filename == "Activate.ps1" || filename == "pydoc" ||
           filename == "pip" || filename == "pip3" || filename.starts_with("pip3.");
}

/// Собрать точки входа установленного инструмента из `entry_points.txt` целевого пакета
/// (паритет с `entrypoints_from_package` в апстримном `uv-tool`) с дополнением из `scripts_dir`.
std::vector<yv::tool::ToolEntrypoint> collect_tool_entrypoints(
    const yv::env_ops::PythonEnvironment& env,
    const yv::PackageName& pkg_name) {
    std::vector<yv::tool::ToolEntrypoint> eps;
    std::set<std::string> seen;
    std::error_code ec;

    fs::path scripts_dir = env.layout.scheme.scripts;
    if (scripts_dir.empty()) {
        scripts_dir = env.root / (env.layout.is_windows() ? "Scripts" : "bin");
    }

    // 1. Читаем entry_points.txt непосредственно у установленного дистрибутива `pkg_name`.
    auto sp = env.site_packages();
    for (const auto& dist : sp.get_packages(pkg_name)) {
        fs::path ep_path = dist.path() / "entry_points.txt";
        if (!fs::is_regular_file(ep_path, ec)) continue;
        auto parsed = yv::install::EntryPoints::read(ep_path, env.layout.python_version.second);
        if (auto* ep = std::get_if<yv::install::EntryPoints>(&parsed)) {
            for (const auto& [script, is_gui] : ep->iter_all()) {
                std::string fname = env.layout.is_windows() ? (script.name + ".exe") : script.name;
                fs::path script_path = scripts_dir / fname;
                if (!fs::exists(script_path, ec)) {
                    yv::install::write_script_launcher(
                        scripts_dir,
                        script,
                        env.layout.sys_executable,
                        env.layout.os_name,
                        is_gui,
                        /*relocatable=*/false);
                }
                if (seen.insert(script.name).second) {
                    eps.push_back(yv::tool::ToolEntrypoint::create(
                        script.name, script_path, pkg_name.as_str()));
                }
            }
        }
    }

    // 2. Дополняем исполняемыми файлами из `scripts_dir` (например, из `.data/scripts`).
    if (fs::is_directory(scripts_dir, ec)) {
        for (const auto& entry : fs::directory_iterator(scripts_dir, ec)) {
            if (!entry.is_regular_file(ec) && !entry.is_symlink(ec)) continue;
            const std::string name = entry.path().filename().string();
            if (is_venv_builtin_script(name) || seen.contains(name)) continue;
            auto perms = entry.status(ec).permissions();
            const bool is_exec = (perms & (fs::perms::owner_exec | fs::perms::group_exec |
                                           fs::perms::others_exec)) != fs::perms::none;
            if (!is_exec) continue;
            seen.insert(name);
            eps.push_back(yv::tool::ToolEntrypoint::create(name, entry.path(), pkg_name.as_str()));
        }
    }

    std::sort(eps.begin(), eps.end());
    return eps;
}

/// Преобразовать `ResolutionGraph` в `yv::dist::Resolution` для `yv::install_ops::install`.
yv::dist::Resolution resolution_from_graph(const yv::resolver::ResolutionGraph& graph) {
    return graph.to_dist_resolution();
}

/// Добавить требования из `-r`/`--with-requirements` файлов.
void append_requirements_files(const std::vector<fs::path>& files,
                               const fs::path& cwd,
                               std::vector<std::string>& out) {
    for (const auto& f : files) {
        fs::path p = f.is_absolute() ? f : (cwd / f);
        auto spec = yv::requirements::RequirementsSpecification::from_file(p);
        for (const auto& entry : spec.requirements) {
            if (!entry.raw.empty()) out.push_back(entry.raw);
        }
    }
}

/// Преобразовать режим линковки CLI в `yv::install::LinkMode`.
yv::install::LinkMode convert_link_mode(yv::cli::LinkMode mode) {
    switch (mode) {
        case yv::cli::LinkMode::Clone: return yv::install::LinkMode::Clone;
        case yv::cli::LinkMode::Copy: return yv::install::LinkMode::Copy;
        case yv::cli::LinkMode::Hardlink: return yv::install::LinkMode::Hardlink;
        case yv::cli::LinkMode::Symlink: return yv::install::LinkMode::Symlink;
    }
    return yv::install::LinkMode::Clone;
}

/// Подсчитать суммарный размер каталога в байтах (для `tool list --show-size`).
std::uint64_t directory_size_bytes(const fs::path& dir) {
    std::uint64_t total = 0;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return 0;
    for (const auto& entry : fs::recursive_directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec)) {
            total += entry.file_size(ec);
        }
    }
    return total;
}

/// Выполнить разрешение и установку требований в окружение инструмента.
void resolve_and_install_into_env(
    const std::vector<std::string>& req_strings,
    const yv::env_ops::PythonEnvironment& env,
    const yv::cli::GlobalArgs& global,
    yv::cache::Cache& cache,
    bool reinstall,
    const yv::command_support::Printer& printer,
    std::ostream& err) {
    const auto index_locations = build_index_locations(global.index);
    yv::client::RegistryClient client(
        yv::client::BaseClient{}, yv::cache::Cache(cache.root()), index_locations);

    yv::dispatch::BuildDispatchConfig dcfg;
    dcfg.client = &client;
    dcfg.cache = &cache;
    dcfg.interpreter = env.interpreter;
    dcfg.python_executable = env.interpreter.sys_executable;
    dcfg.index_locations = index_locations;
    dcfg.offline = global.offline;
    if (global.resolver.no_build_isolation) {
        dcfg.build_isolation = yv::types::BuildIsolation::shared();
    }
    yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
    auto db = dispatch.make_distribution_database();

    yv::resolve_ops::ResolveRequest rreq;
    rreq.index_locations = index_locations;
    rreq.interpreter = env.interpreter;
    rreq.offline = global.offline;
    rreq.resolver_options.universal = false;
    rreq.resolver_options.marker_env = env.interpreter.markers();
    for (const auto& rs : req_strings) {
        auto parsed = yv::Requirement::parse(rs);
        rreq.manifest.requirements.emplace_back(std::move(parsed), yv::dist::RequirementSource{}, rs);
    }

    auto resolved = yv::resolve_ops::resolve(rreq, *db, printer, err);

    yv::install_ops::InstallRequest ireq;
    ireq.resolution = resolution_from_graph(resolved.graph);
    ireq.modifications = yv::install_ops::Modifications::Exact;
    ireq.reinstall = reinstall ? yv::configuration::Reinstall::all()
                               : yv::configuration::Reinstall::none();
    ireq.link_mode = convert_link_mode(global.installer.link_mode);
    ireq.compile_bytecode = global.installer.compile_bytecode;

    auto sp = env.site_packages();
    (void)yv::install_ops::install(ireq, *db, sp, env.layout, cache, printer, err);
}

} // namespace

yv::command_support::ExitStatus tool_run(
    const yv::cli::ToolRunArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        if (args.command.empty()) {
            err << "error: Provide a command to run (e.g., `yv tool run <command>`)\n";
            return yv::command_support::ExitStatus::Failure;
        }

        const std::string raw_cmd = args.command[0];
        // Поддержка синтаксиса `pkg@version` в `yvx foo@1.2.3`.
        std::string executable_name = raw_cmd;
        std::string primary_req = args.from.value_or(raw_cmd);
        if (!args.from.has_value()) {
            const auto at = raw_cmd.find('@');
            if (at != std::string::npos && at > 0 && at + 1 < raw_cmd.size()) {
                executable_name = raw_cmd.substr(0, at);
                std::string ver_part = raw_cmd.substr(at + 1);
                if (ver_part == "latest") {
                    primary_req = executable_name;
                } else {
                    primary_req = executable_name + "==" + ver_part;
                }
            }
        }

        std::vector<std::string> all_reqs;
        all_reqs.push_back(primary_req);
        for (const auto& w : args.with) all_reqs.push_back(w);
        append_requirements_files(args.with_requirements, cwd, all_reqs);

        auto base_interp = select_interpreter(args.python);
        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);

        auto env = yv::env_ops::get_or_init_ephemeral_environment(
            all_reqs, base_interp, cache, args.isolated || args.upgrade);

        // Если окружение пустое или запрошено обновление — устанавливаем инструмент.
        auto sp = env.site_packages();
        const bool need_install = args.isolated || args.upgrade || sp.is_empty() ||
                                  !fs::exists(env.layout.scheme.scripts / executable_name);
        if (need_install) {
            resolve_and_install_into_env(
                all_reqs, env, global, cache, args.upgrade, printer, err);
        }

        // Формируем argv для запуска инструмента.
        std::vector<std::string> argv;
        fs::path bin_candidate = env.layout.scheme.scripts / executable_name;
        if (fs::exists(bin_candidate)) {
            argv.push_back(bin_candidate.string());
        } else {
            // Фолбэк: пробуем `python -m <module>` внутри эфемерного окружения.
            argv.push_back(env.interpreter.sys_executable.string());
            argv.push_back("-m");
            std::string mod = executable_name;
            std::replace(mod.begin(), mod.end(), '-', '_');
            argv.push_back(mod);
        }
        for (std::size_t i = 1; i < args.command.size(); ++i) {
            argv.push_back(args.command[i]);
        }
        for (const auto& pa : args.passthrough_args) {
            argv.push_back(pa);
        }

        yv::unix_util::SubprocessOptions sopts;
        sopts.cwd = global.directory.value_or(cwd);
        sopts.capture_stdout = false;
        sopts.capture_stderr = false;
        sopts.env_set = parse_env_files(args.env_file, cwd);
        sopts.env_set.emplace_back("VIRTUAL_ENV", env.root.string());
        const char* cur_path = std::getenv("PATH");
        std::string new_path = env.layout.scheme.scripts.string();
        if (cur_path && *cur_path) {
            new_path += ":";
            new_path += cur_path;
        }
        sopts.env_set.emplace_back("PATH", std::move(new_path));

        auto run_res = yv::unix_util::run_subprocess(argv, sopts);
        if (run_res.exec_failed) {
            err << "error: Failed to spawn `" << argv[0] << "`: " << run_res.error_message << "\n";
            return yv::command_support::ExitStatus::Failure;
        }
        return yv::command_support::ExitStatus::external(
            static_cast<std::uint8_t>(run_res.exit_code & 0xFF));
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus tool_install(
    const yv::cli::ToolInstallArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        std::string raw_spec;
        if (args.package.has_value() && !args.package->empty()) {
            raw_spec = *args.package;
        } else if (!args.packages.empty()) {
            raw_spec = args.packages[0];
        } else {
            err << "error: Provide a package name to install\n";
            return yv::command_support::ExitStatus::Failure;
        }

        const std::string primary_req = !args.from.empty() ? args.from[0] : raw_spec;
        auto parsed_req = yv::Requirement::parse(primary_req);
        auto pkg_name = yv::PackageName::parse(parsed_req.name);

        std::vector<std::string> all_reqs;
        all_reqs.push_back(primary_req);
        for (const auto& w : args.with) all_reqs.push_back(w);
        append_requirements_files(args.with_requirements, cwd, all_reqs);

        auto base_interp = select_interpreter(args.python);
        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);

        auto tools = yv::tool::InstalledTools::from_settings().init();
        auto lock = tools.lock();

        auto venv = tools.create_environment(pkg_name, base_interp);
        auto env = yv::env_ops::PythonEnvironment::from_root(venv.root());

        resolve_and_install_into_env(
            all_reqs, env, global, cache, args.reinstall || args.upgrade, printer, err);

        auto entrypoints = collect_tool_entrypoints(env, pkg_name);
        const fs::path bin_dir = tools.bin_dir();
        auto ep_res = tools.install_entrypoints(pkg_name.as_str(), bin_dir, entrypoints, args.force);
        if (!ep_res.conflicts.empty()) {
            err << "error: Entrypoint conflicts detected (pass `--force` to overwrite):\n";
            for (const auto& c : ep_res.conflicts) err << "  - " << c << "\n";
            return yv::command_support::ExitStatus::Failure;
        }

        yv::tool::ToolOptions opts;
        opts.index_url = global.index.index_url;
        opts.no_build_isolation = global.resolver.no_build_isolation;
        opts.compile_bytecode = global.installer.compile_bytecode;
        opts.offline = global.offline;

        auto spec = yv::tool::ToolSpec::create(
            all_reqs,
            /*constraints=*/{},
            /*overrides=*/{},
            /*excludes=*/{},
            /*build_constraints=*/{},
            args.python,
            entrypoints,
            opts);
        tools.add_tool_receipt(pkg_name, spec);

        if (printer.stderr_enabled()) {
            if (!entrypoints.empty()) {
                err << "Installed " << entrypoints.size()
                    << (entrypoints.size() == 1 ? " executable: " : " executables: ");
                for (std::size_t i = 0; i < entrypoints.size(); ++i) {
                    if (i > 0) err << ", ";
                    err << entrypoints[i].name;
                }
                err << "\n";
            } else {
                err << "Installed tool `" << pkg_name.as_str() << "`\n";
            }
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus tool_upgrade(
    const yv::cli::ToolUpgradeArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        auto tools = yv::tool::InstalledTools::from_settings();
        auto installed = tools.list_tools();
        std::vector<yv::tool::Tool> targets;
        if (args.all) {
            targets = installed;
        } else {
            if (args.packages.empty()) {
                err << "error: Provide tool names to upgrade or pass `--all`\n";
                return yv::command_support::ExitStatus::Failure;
            }
            for (const auto& name : args.packages) {
                auto pkg = yv::PackageName::parse(name);
                auto found = tools.get_tool(pkg);
                if (!found.has_value()) {
                    err << "error: Tool `" << name << "` is not installed\n";
                    return yv::command_support::ExitStatus::Failure;
                }
                targets.push_back(std::move(*found));
            }
        }

        if (targets.empty()) {
            if (printer.stderr_enabled()) err << "Nothing to upgrade\n";
            return yv::command_support::ExitStatus::Success;
        }

        for (const auto& t : targets) {
            yv::cli::ToolInstallArgs iargs;
            iargs.package = t.requirements().empty() ? t.name : t.requirements()[0];
            for (std::size_t i = 1; i < t.requirements().size(); ++i) {
                iargs.with.push_back(t.requirements()[i]);
            }
            iargs.python = t.python();
            iargs.force = true;
            iargs.upgrade = true;
            iargs.reinstall = args.reinstall;
            auto st = tool_install(iargs, global, cwd, printer, out, err);
            if (!st.is_success()) return st;
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus tool_list(
    const yv::cli::ToolListArgs& args,
    const yv::cli::GlobalArgs& /*global*/,
    const fs::path& /*cwd*/,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        auto tools = yv::tool::InstalledTools::from_settings();
        auto list = tools.list_tools();
        if (list.empty()) {
            err << "No tools installed\n";
            return yv::command_support::ExitStatus::Success;
        }

        std::set<std::string> filter;
        for (const auto& p : args.package) filter.insert(yv::PackageName::normalize(p));

        for (const auto& t : list) {
            if (!filter.empty() && !filter.contains(yv::PackageName::normalize(t.name))) {
                continue;
            }
            out << t.name;
            if (!t.requirements().empty() && args.show_version_specifiers) {
                out << " (" << t.requirements()[0] << ")";
            }
            if (args.show_paths) {
                out << " (" << t.environment_path.string() << ")";
            }
            if (args.show_python && !t.python_version.empty()) {
                out << " [Python " << t.python_version << "]";
            }
            if (args.show_size) {
                out << " [" << yv::command_support::format_bytes(directory_size_bytes(t.environment_path)) << "]";
            }
            out << "\n";
            for (const auto& ep : t.entrypoints) {
                out << "- " << ep.name;
                if (args.show_paths) {
                    out << " (" << ep.install_path.string() << ")";
                }
                out << "\n";
            }
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus tool_uninstall(
    const yv::cli::ToolUninstallArgs& args,
    const yv::cli::GlobalArgs& /*global*/,
    const fs::path& /*cwd*/,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        auto tools = yv::tool::InstalledTools::from_settings();
        auto lock = tools.lock();

        std::vector<yv::tool::Tool> targets;
        if (args.all) {
            targets = tools.list_tools();
        } else {
            if (args.packages.empty()) {
                err << "error: Provide tool names to uninstall or pass `--all`\n";
                return yv::command_support::ExitStatus::Failure;
            }
            for (const auto& name : args.packages) {
                auto pkg = yv::PackageName::parse(name);
                auto found = tools.get_tool(pkg);
                if (!found.has_value()) {
                    err << "error: `" << name << "` is not installed\n";
                    return yv::command_support::ExitStatus::Failure;
                }
                targets.push_back(std::move(*found));
            }
        }

        for (const auto& t : targets) {
            auto pkg = yv::PackageName::parse(t.name);
            auto removed = tools.remove_entrypoints(t.entrypoints);
            tools.remove_environment(pkg);
            if (printer.stderr_enabled()) {
                if (!removed.empty()) {
                    err << "Uninstalled " << removed.size()
                        << (removed.size() == 1 ? " executable: " : " executables: ");
                    for (std::size_t i = 0; i < removed.size(); ++i) {
                        if (i > 0) err << ", ";
                        err << removed[i];
                    }
                    err << "\n";
                } else {
                    err << "Uninstalled `" << t.name << "`\n";
                }
            }
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus tool_dir(
    const yv::cli::ToolDirArgs& args,
    const yv::cli::GlobalArgs& /*global*/,
    const fs::path& /*cwd*/,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        auto tools = yv::tool::InstalledTools::from_settings();
        out << (args.bin ? tools.bin_dir() : tools.root()).string() << "\n";
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus tool_update_shell(
    const yv::cli::ToolUpdateShellArgs& /*args*/,
    const yv::cli::GlobalArgs& /*global*/,
    const fs::path& /*cwd*/,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        auto tools = yv::tool::InstalledTools::from_settings();
        auto res = yv::tool::update_shell_path(tools.bin_dir());
        if (printer.stderr_enabled()) {
            if (res.modified_files.empty()) {
                err << "`" << tools.bin_dir().string() << "` is already on PATH\n";
            } else {
                for (const auto& f : res.modified_files) {
                    err << "Updated `" << f.string() << "`\n";
                }
            }
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus run_tool_command(
    const yv::cli::ToolCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    return std::visit(
        [&](const auto& sub) -> yv::command_support::ExitStatus {
            using T = std::decay_t<decltype(sub)>;
            if constexpr (std::is_same_v<T, yv::cli::ToolRunArgs>) {
                return tool_run(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::ToolInstallArgs>) {
                return tool_install(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::ToolUpgradeArgs>) {
                return tool_upgrade(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::ToolListArgs>) {
                return tool_list(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::ToolUninstallArgs>) {
                return tool_uninstall(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::ToolDirArgs>) {
                return tool_dir(sub, global, cwd, printer, out, err);
            } else {
                return tool_update_shell(sub, global, cwd, printer, out, err);
            }
        },
        cmd);
}

} // namespace yv::tool_cmd
