#pragma once

// Внутренние вспомогательные функции для yv-pip-commands.

#include "yv/cli.hpp"
#include "yv/configuration.hpp"
#include "yv/distribution_types.hpp"
#include "yv/environment_operations.hpp"
#include "yv/install_wheel.hpp"
#include "yv/python_discovery.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/resolver.hpp"

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace yv::pip_cmd::detail {

namespace fs = std::filesystem;

/// Вычислить эффективную рабочую директорию с учётом `-C/--directory`.
inline fs::path effective_dir(const yv::cli::GlobalArgs& global, const fs::path& cwd) {
    if (global.directory.has_value() && !global.directory->empty()) {
        return global.directory->is_absolute() ? *global.directory : (cwd / *global.directory);
    }
    return cwd;
}

/// Построить `IndexLocations` из `GlobalArgs::index`.
inline yv::dist::IndexLocations build_index_locations(const yv::cli::IndexArgs& idx_args) {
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

/// Построить `BuildOptions` из `GlobalArgs::resolver`.
inline yv::configuration::BuildOptions build_options_from_cli(const yv::cli::ResolverArgs& r) {
    yv::configuration::BuildOptions opts;
    std::vector<yv::PackageName> nb_pkgs;
    for (const auto& spec : r.no_binary) {
        if (spec == ":all:") {
            opts.no_binary_mode = yv::configuration::NoBinary::all();
        } else if (spec == ":none:") {
            opts.no_binary_mode = yv::configuration::NoBinary::none();
        } else if (auto pkg = yv::PackageName::try_parse(spec)) {
            nb_pkgs.push_back(*pkg);
        }
    }
    if (!nb_pkgs.empty() && opts.no_binary_mode.is_none()) {
        opts.no_binary_mode = yv::configuration::NoBinary::from_packages(std::move(nb_pkgs));
    }

    std::vector<yv::PackageName> nbld_pkgs;
    for (const auto& spec : r.no_build) {
        if (spec == ":all:") {
            opts.no_build_mode = yv::configuration::NoBuild::all();
        } else if (spec == ":none:") {
            opts.no_build_mode = yv::configuration::NoBuild::none();
        } else if (auto pkg = yv::PackageName::try_parse(spec)) {
            nbld_pkgs.push_back(*pkg);
        }
    }
    if (!nbld_pkgs.empty() && opts.no_build_mode.is_none()) {
        opts.no_build_mode = yv::configuration::NoBuild::from_packages(std::move(nbld_pkgs));
    }
    return opts;
}

/// Преобразовать `LinkMode` из CLI.
inline yv::install::LinkMode convert_link_mode(yv::cli::LinkMode m) {
    switch (m) {
        case yv::cli::LinkMode::Clone: return yv::install::LinkMode::Clone;
        case yv::cli::LinkMode::Copy: return yv::install::LinkMode::Copy;
        case yv::cli::LinkMode::Hardlink: return yv::install::LinkMode::Hardlink;
        case yv::cli::LinkMode::Symlink: return yv::install::LinkMode::Symlink;
    }
    return yv::install::LinkMode::Clone;
}

/// Преобразовать `ResolutionMode` из CLI.
inline yv::resolver::ResolutionMode convert_resolution_mode(yv::cli::ResolutionMode m) {
    switch (m) {
        case yv::cli::ResolutionMode::Highest: return yv::resolver::ResolutionMode::Highest;
        case yv::cli::ResolutionMode::Lowest: return yv::resolver::ResolutionMode::Lowest;
        case yv::cli::ResolutionMode::LowestDirect: return yv::resolver::ResolutionMode::LowestDirect;
    }
    return yv::resolver::ResolutionMode::Highest;
}

/// Преобразовать `PrereleaseMode` из CLI.
inline yv::resolver::PrereleaseMode convert_prerelease_mode(yv::cli::PrereleaseMode m) {
    switch (m) {
        case yv::cli::PrereleaseMode::Disallow: return yv::resolver::PrereleaseMode::Disallow;
        case yv::cli::PrereleaseMode::Allow: return yv::resolver::PrereleaseMode::Allow;
        case yv::cli::PrereleaseMode::IfNecessary: return yv::resolver::PrereleaseMode::IfNecessary;
        case yv::cli::PrereleaseMode::Explicit: return yv::resolver::PrereleaseMode::Explicit;
        case yv::cli::PrereleaseMode::IfNecessaryOrExplicit:
            return yv::resolver::PrereleaseMode::IfNecessaryOrExplicit;
    }
    return yv::resolver::PrereleaseMode::IfNecessary;
}

/// Найти целевое окружение Python для `yv pip ...`:
/// 1. Явный `--python` (путь к venv или бинарю python, или запрос версии)
/// 2. `VIRTUAL_ENV` (если не задан явный `--system`)
/// 3. `.venv` в текущей/родительской директории (если не задан явный `--system`)
/// 4. Системный интерпретатор (при `explicit_system == true` или как фолбэк при `allow_system == true`).
inline yv::env_ops::PythonEnvironment discover_pip_environment(
    const std::optional<std::string>& python_opt,
    bool allow_system,
    const fs::path& work_dir,
    bool explicit_system = false) {
    std::error_code ec;

    auto from_interpreter = [](const yv::python::Interpreter& interp) {
        yv::env_ops::PythonEnvironment env;
        env.interpreter = interp;
        env.root = interp.sys_prefix.empty() ? interp.sys_executable.parent_path().parent_path()
                                             : interp.sys_prefix;
        env.layout = yv::env_ops::PythonEnvironment::layout_from_interpreter(interp);
        return env;
    };

    // 1. Явный --python
    if (python_opt.has_value() && !python_opt->empty()) {
        fs::path p(*python_opt);
        if (!p.is_absolute() && fs::exists(work_dir / p, ec)) {
            p = work_dir / p;
        }
        if (fs::is_directory(p, ec) && yv::python::is_valid_virtualenv_root(p)) {
            return yv::env_ops::PythonEnvironment::from_root(p);
        }
        if (fs::is_regular_file(p, ec) || fs::is_symlink(p, ec)) {
            auto q = yv::python::Interpreter::query(p, yv::python::PythonSource::ProvidedPath);
            if (auto* interp = std::get_if<yv::python::Interpreter>(&q)) {
                return from_interpreter(*interp);
            }
        }
        auto req = yv::python::PythonRequest::parse(*python_opt);
        auto res = yv::python::ExecutableQuery::from_request(req)
                       .with_working_directory(work_dir)
                       .perform();
        if (auto* interp = std::get_if<yv::python::Interpreter>(&res)) {
            return from_interpreter(*interp);
        }
        throw std::runtime_error("Failed to locate Python interpreter `" + *python_opt + "`");
    }

    // 2. Активный VIRTUAL_ENV и обнаружение `.venv` (если не передан явный `--system`)
    if (!explicit_system) {
        if (const char* venv = std::getenv("VIRTUAL_ENV"); venv != nullptr && *venv != '\0') {
            fs::path vp(venv);
            if (yv::python::is_valid_virtualenv_root(vp)) {
                return yv::env_ops::PythonEnvironment::from_root(vp);
            }
        }

        // 3. Обнаружение `.venv` вверх от `work_dir`
        if (auto proj_venv = yv::python::find_project_virtualenv(work_dir); proj_venv.has_value()) {
            return yv::env_ops::PythonEnvironment::from_root(*proj_venv);
        }
    }

    // 4. Системный интерпретатор (если разрешено или как последний фолбэк для read-only инспекции)
    if (allow_system || explicit_system) {
        auto def = yv::python::Interpreter::find_default_python();
        if (def.has_value()) {
            return from_interpreter(*def);
        }
    }

    throw std::runtime_error(
        "No virtual environment found; run `yv venv` to create an environment, "
        "or pass `--system` to install into a non-virtual environment");
}

} // namespace yv::pip_cmd::detail
