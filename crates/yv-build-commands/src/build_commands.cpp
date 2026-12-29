// yv-build-commands: реализация команд `yv build` и `yv build-backend`.

#include "yv/build_commands.hpp"

#include "yv/build_backend.hpp"
#include "yv/cache.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/dirs.hpp"
#include "yv/dispatch.hpp"
#include "yv/python_discovery.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/workspace.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

namespace yv::build_cmd {

namespace fs = std::filesystem;

namespace {

/// Разобрать `--config-setting KEY=VALUE` в `ConfigSettings`.
yv::dist::ConfigSettings parse_config_settings(const std::vector<std::string>& raw) {
    yv::dist::ConfigSettings cs;
    for (const auto& entry : raw) {
        const auto eq = entry.find('=');
        if (eq == std::string::npos) {
            cs.insert(entry, "");
        } else {
            cs.insert(entry.substr(0, eq), entry.substr(eq + 1));
        }
    }
    return cs;
}

/// Построить `IndexLocations` из глобальных опций CLI.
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

/// Выбрать интерпретатор Python с учётом `--python`.
std::optional<yv::python::Interpreter> select_interpreter(const std::optional<std::string>& req) {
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
    return yv::python::Interpreter::find_default_python();
}

/// Определить каталоги собираемых пакетов (один проект или участники воркспейса).
std::vector<fs::path> resolve_build_targets(const yv::cli::BuildArgs& args,
                                            const fs::path& base_dir) {
    if (args.src.has_value() && !args.src->empty()) {
        fs::path src = args.src->is_absolute() ? *args.src : (base_dir / *args.src);
        return {src.lexically_normal()};
    }

    if (args.all_packages || !args.package.empty()) {
        auto ws = yv::workspace::Workspace::discover(base_dir);
        std::vector<fs::path> targets;
        if (args.all_packages) {
            for (const auto& [_, member] : ws.packages()) {
                targets.push_back(member.root_dir);
            }
        } else {
            for (const auto& pkg_name : args.package) {
                const auto* member = ws.find_package(pkg_name);
                if (!member) {
                    throw std::runtime_error("Package `" + pkg_name + "` not found in workspace");
                }
                targets.push_back(member->root_dir);
            }
        }
        return targets;
    }

    return {base_dir.lexically_normal()};
}

} // namespace

yv::command_support::ExitStatus build(
    const yv::cli::BuildArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path base_dir = global.directory.has_value()
                                      ? (global.directory->is_absolute()
                                             ? *global.directory
                                             : (cwd / *global.directory))
                                      : cwd;

        const auto targets = resolve_build_targets(args, base_dir);
        if (targets.empty()) {
            err << "error: No buildable packages found\n";
            return yv::command_support::ExitStatus::Failure;
        }

        // Режим --list: показать файлы, попадающие в сборку.
        if (args.list) {
            for (const auto& src_dir : targets) {
                auto settings = yv::build_backend::BuildBackendSettings::from_source_tree(src_dir);
                const bool want_sdist = args.sdist || (!args.sdist && !args.wheel);
                const bool want_wheel = args.wheel || (!args.sdist && !args.wheel);
                if (want_sdist) {
                    auto files = yv::build_backend::list_sdist_files(src_dir, settings);
                    out << "Source distribution files (" << src_dir.filename().string() << "):\n";
                    for (const auto& f : files) {
                        out << "  " << f.archive_path << "\n";
                    }
                }
                if (want_wheel) {
                    auto files = yv::build_backend::list_wheel_files(src_dir, settings);
                    out << "Wheel files (" << src_dir.filename().string() << "):\n";
                    for (const auto& f : files) {
                        out << "  " << f.wheel_path << "\n";
                    }
                }
            }
            return yv::command_support::ExitStatus::Success;
        }

        const bool build_sdist_flag = args.sdist || (!args.sdist && !args.wheel);
        const bool build_wheel_flag = args.wheel || (!args.sdist && !args.wheel);

        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);
        const auto idx_locs = build_index_locations(global.index);
        yv::client::RegistryClient client(
            yv::client::BaseClient{}, yv::cache::Cache(cache.root()), idx_locs);

        yv::dispatch::BuildDispatchConfig cfg;
        cfg.client = &client;
        cfg.cache = &cache;
        cfg.interpreter = select_interpreter(args.python);
        if (cfg.interpreter.has_value()) {
            cfg.python_executable = cfg.interpreter->sys_executable;
        }
        cfg.index_locations = idx_locs;
        cfg.config_settings = parse_config_settings(args.config_setting);
        if (args.no_build_isolation || global.resolver.no_build_isolation) {
            cfg.build_isolation = yv::types::BuildIsolation::shared();
        }
        cfg.offline = global.offline;

        yv::dispatch::BuildDispatch dispatch(std::move(cfg));

        for (const auto& src_dir : targets) {
            const fs::path out_dir = args.out_dir.has_value()
                                         ? (args.out_dir->is_absolute() ? *args.out_dir
                                                                        : (base_dir / *args.out_dir))
                                         : (src_dir / "dist");
            fs::create_directories(out_dir);

            if (build_sdist_flag) {
                if (printer.stderr_enabled()) {
                    err << "Building source distribution...\n";
                }
                auto res = dispatch.build_sdist_artifact(src_dir, out_dir);
                if (auto* berr = std::get_if<yv::dispatch::BuildDispatchError>(&res)) {
                    err << "error: Failed to build source distribution: " << berr->what() << "\n";
                    return yv::command_support::ExitStatus::Failure;
                }
                const auto& art = std::get<yv::build_frontend::BuildArtifact>(res);
                if (printer.stderr_enabled()) {
                    err << "Successfully built " << art.path.string() << "\n";
                }
            }

            if (build_wheel_flag) {
                if (printer.stderr_enabled()) {
                    err << "Building wheel...\n";
                }
                auto res = dispatch.build_wheel_artifact(src_dir, out_dir, /*editable=*/false);
                if (auto* berr = std::get_if<yv::dispatch::BuildDispatchError>(&res)) {
                    err << "error: Failed to build wheel: " << berr->what() << "\n";
                    return yv::command_support::ExitStatus::Failure;
                }
                const auto& art = std::get<yv::build_frontend::BuildArtifact>(res);
                if (printer.stderr_enabled()) {
                    err << "Successfully built " << art.path.string() << "\n";
                }
            }
        }

        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus build_backend(
    const yv::cli::BuildBackendArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path src_dir = global.directory.has_value()
                                     ? (global.directory->is_absolute()
                                            ? *global.directory
                                            : (cwd / *global.directory))
                                     : cwd;
        auto settings = yv::build_backend::BuildBackendSettings::from_source_tree(src_dir);

        const std::string& cmd = args.command;
        if (cmd == "build-wheel") {
            const fs::path wheel_dir = args.wheel_directory.value_or(src_dir / "dist");
            fs::create_directories(wheel_dir);
            const fs::path meta_dir = args.metadata_directory.value_or(fs::path{});
            std::string filename =
                yv::build_backend::build_wheel(src_dir, wheel_dir, settings, meta_dir);
            out << filename << "\n";
            return yv::command_support::ExitStatus::Success;
        }
        if (cmd == "build-editable") {
            const fs::path wheel_dir = args.wheel_directory.value_or(src_dir / "dist");
            fs::create_directories(wheel_dir);
            std::string filename =
                yv::build_backend::build_editable(src_dir, wheel_dir, settings);
            out << filename << "\n";
            return yv::command_support::ExitStatus::Success;
        }
        if (cmd == "build-sdist") {
            const fs::path sdist_dir = args.sdist_directory.value_or(src_dir / "dist");
            fs::create_directories(sdist_dir);
            std::string filename =
                yv::build_backend::build_sdist(src_dir, sdist_dir, settings);
            out << filename << "\n";
            return yv::command_support::ExitStatus::Success;
        }
        if (cmd == "prepare-metadata-for-build-wheel") {
            const fs::path meta_dir = args.metadata_directory.value_or(src_dir / "dist");
            fs::create_directories(meta_dir);
            std::string dist_info =
                yv::build_backend::prepare_metadata_for_build_wheel(src_dir, meta_dir, settings);
            out << dist_info << "\n";
            return yv::command_support::ExitStatus::Success;
        }
        if (cmd == "prepare-metadata-for-build-editable") {
            const fs::path meta_dir = args.metadata_directory.value_or(src_dir / "dist");
            fs::create_directories(meta_dir);
            std::string dist_info =
                yv::build_backend::prepare_metadata_for_build_editable(src_dir, meta_dir, settings);
            out << dist_info << "\n";
            return yv::command_support::ExitStatus::Success;
        }
        if (cmd == "get-requires-for-build-wheel" || cmd == "get-requires-for-build-sdist" ||
            cmd == "get-requires-for-build-editable") {
            // Нативный бэкенд yv_build не требует дополнительных динамических зависимостей.
            return yv::command_support::ExitStatus::Success;
        }

        err << "error: Unknown build-backend command `" << cmd << "`\n";
        return yv::command_support::ExitStatus::Failure;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

} // namespace yv::build_cmd
