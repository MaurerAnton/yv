#pragma once

// Внутренние вспомогательные функции для yv-project-commands.

#include "yv/cache.hpp"
#include "yv/cli.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/configuration.hpp"
#include "yv/dispatch.hpp"
#include "yv/distribution_types.hpp"
#include "yv/environment_operations.hpp"
#include "yv/install_operations.hpp"
#include "yv/install_wheel.hpp"
#include "yv/lock_operations.hpp"
#include "yv/python_discovery.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/resolver.hpp"
#include "yv/workspace.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace yv::project_cmd::detail {

namespace fs = std::filesystem;

/// Вычислить стартовый каталог проекта с учётом `--project` / `-C`.
inline fs::path effective_project_dir(const yv::cli::GlobalArgs& global, const fs::path& cwd) {
    if (global.project.has_value() && !global.project->empty()) {
        return global.project->is_absolute() ? *global.project : (cwd / *global.project);
    }
    if (global.directory.has_value() && !global.directory->empty()) {
        return global.directory->is_absolute() ? *global.directory : (cwd / *global.directory);
    }
    return cwd;
}

/// Построить `IndexLocations` из `GlobalArgs::index` и опционального `pyproject.toml`.
inline yv::dist::IndexLocations build_index_locations(
    const yv::cli::IndexArgs& idx_args,
    const yv::workspace::Workspace* ws = nullptr) {
    std::vector<yv::dist::Index> indexes;
    bool cli_specified = false;
    if (!idx_args.no_index) {
        if (idx_args.index_url.has_value() && !idx_args.index_url->empty()) {
            indexes.emplace_back(yv::dist::IndexUrl::parse(*idx_args.index_url), false, true, false);
            cli_specified = true;
        } else if (idx_args.default_index.has_value() && !idx_args.default_index->empty()) {
            indexes.emplace_back(yv::dist::IndexUrl::parse(*idx_args.default_index), false, true, false);
            cli_specified = true;
        } else if (idx_args.index.has_value() && !idx_args.index->empty()) {
            indexes.emplace_back(yv::dist::IndexUrl::parse(*idx_args.index), false, true, false);
            cli_specified = true;
        }
        for (const auto& extra : idx_args.extra_index_url) {
            if (!extra.empty()) {
                indexes.emplace_back(yv::dist::IndexUrl::parse(extra), false, false, false);
            }
        }
        // Индексы из `[tool.uv.index]` проекта.
        if (ws != nullptr && ws->pyproject_toml().tool_uv.has_value()) {
            for (const auto& wi : ws->pyproject_toml().tool_uv->index) {
                if (!wi.url.empty()) {
                    indexes.emplace_back(
                        yv::dist::IndexUrl::parse(wi.url), wi.explicit_index, wi.default_index, false);
                    if (wi.default_index) cli_specified = true;
                }
            }
        }
        if (!cli_specified && indexes.empty()) {
            indexes.emplace_back(yv::dist::IndexUrl::pypi(), false, true, false);
        }
    }

    std::vector<yv::dist::Index> flat;
    for (const auto& fl : idx_args.find_links) {
        if (!fl.empty()) {
            flat.emplace_back(yv::dist::IndexUrl::parse(fl), false, false, false);
        }
    }
    return yv::dist::IndexLocations(std::move(indexes), std::move(flat), idx_args.no_index);
}

/// Построить `BuildOptions` из `GlobalArgs::resolver`.
inline yv::configuration::BuildOptions build_options_from_cli(const yv::cli::ResolverArgs& r) {
    yv::configuration::BuildOptions opts;
    for (const auto& spec : r.no_binary) {
        if (spec == ":all:") opts.no_binary = yv::configuration::NoBinary::all();
        else if (spec == ":none:") opts.no_binary = yv::configuration::NoBinary::none();
        else if (auto pkg = yv::PackageName::try_parse(spec)) opts.no_binary.packages.push_back(*pkg);
    }
    for (const auto& spec : r.no_build) {
        if (spec == ":all:") opts.no_build = yv::configuration::NoBuild::all();
        else if (spec == ":none:") opts.no_build = yv::configuration::NoBuild::none();
        else if (auto pkg = yv::PackageName::try_parse(spec)) opts.no_build.packages.push_back(*pkg);
    }
    return opts;
}

inline yv::install::LinkMode convert_link_mode(yv::cli::LinkMode m) {
    switch (m) {
        case yv::cli::LinkMode::Clone: return yv::install::LinkMode::Clone;
        case yv::cli::LinkMode::Copy: return yv::install::LinkMode::Copy;
        case yv::cli::LinkMode::Hardlink: return yv::install::LinkMode::Hardlink;
        case yv::cli::LinkMode::Symlink: return yv::install::LinkMode::Symlink;
    }
    return yv::install::LinkMode::Clone;
}

inline yv::resolver::ResolutionMode convert_resolution_mode(yv::cli::ResolutionMode m) {
    switch (m) {
        case yv::cli::ResolutionMode::Highest: return yv::resolver::ResolutionMode::Highest;
        case yv::cli::ResolutionMode::Lowest: return yv::resolver::ResolutionMode::Lowest;
        case yv::cli::ResolutionMode::LowestDirect: return yv::resolver::ResolutionMode::LowestDirect;
    }
    return yv::resolver::ResolutionMode::Highest;
}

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

/// Выбрать базовый интерпретатор Python с учётом `--python` и `.python-version`.
inline yv::python::Interpreter select_base_interpreter(
    const std::optional<std::string>& python_opt,
    const fs::path& work_dir) {
    std::optional<std::string> req_str = python_opt;
    if (!req_str.has_value() || req_str->empty()) {
        fs::path pv = work_dir / ".python-version";
        std::error_code ec;
        if (fs::is_regular_file(pv, ec)) {
            std::ifstream in(pv);
            std::string line;
            while (std::getline(in, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
                if (!line.empty() && line[0] != '#') {
                    req_str = line;
                    break;
                }
            }
        }
    }

    if (req_str.has_value() && !req_str->empty()) {
        fs::path p(*req_str);
        std::error_code ec;
        if (fs::exists(p, ec)) {
            auto q = yv::python::Interpreter::query(p, yv::python::PythonSource::ProvidedPath);
            if (auto* interp = std::get_if<yv::python::Interpreter>(&q)) {
                return *interp;
            }
        }
        try {
            auto parsed = yv::python::PythonRequest::parse(*req_str);
            auto found = yv::python::ExecutableQuery::from_request(parsed)
                             .with_working_directory(work_dir)
                             .perform();
            if (auto* interp = std::get_if<yv::python::Interpreter>(&found)) {
                return *interp;
            }
        } catch (...) {
        }
    }

    auto def = yv::python::Interpreter::find_default_python();
    if (!def.has_value()) {
        throw std::runtime_error("No Python interpreter found on the system");
    }
    return *def;
}

/// Прочитать `.env` файлы в список пар `(ключ, значение)`.
inline std::vector<std::pair<std::string, std::string>> read_env_files(
    const std::vector<fs::path>& env_files,
    const fs::path& base_dir) {
    std::vector<std::pair<std::string, std::string>> vars;
    for (const auto& ef : env_files) {
        fs::path p = ef.is_absolute() ? ef : (base_dir / ef);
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

} // namespace yv::project_cmd::detail
