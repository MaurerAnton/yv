// yv-pip-commands: реализация `yv pip freeze`, `list`, `show`, `tree`, `check`, `latest`, `debug`.

#include "yv/pip_commands.hpp"
#include "pip_env.hpp"

#include "yv/cache.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/dispatch.hpp"
#include "yv/installer.hpp"
#include "yv/pypi_types.hpp"
#include "yv/resolve_operations.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <map>
#include <ostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace yv::pip_cmd {

namespace fs = std::filesystem;

namespace {

/// Прочитать `CoreMetadata` из `.dist-info/METADATA` (или `.egg-info/PKG-INFO`).
std::optional<yv::pypi::CoreMetadata> load_dist_metadata(const yv::dist::InstalledDist& dist) {
    fs::path meta_path = dist.path() / "METADATA";
    std::error_code ec;
    if (!fs::is_regular_file(meta_path, ec)) {
        meta_path = dist.path() / "PKG-INFO";
    }
    if (!fs::is_regular_file(meta_path, ec)) return std::nullopt;
    std::ifstream in(meta_path, std::ios::binary);
    if (!in.is_open()) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    try {
        return yv::pypi::CoreMetadata::parse(ss.str());
    } catch (...) {
        return std::nullopt;
    }
}

/// Получить отсортированный список установленных дистрибутивов.
std::vector<yv::dist::InstalledDist> sorted_installed(const yv::installer::SitePackages& sp) {
    auto list = sp.iter();
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
        std::string na = yv::PackageName::normalize(a.name());
        std::string nb = yv::PackageName::normalize(b.name());
        if (na != nb) return na < nb;
        return a.version() < b.version();
    });
    return list;
}

} // namespace

yv::command_support::ExitStatus pip_freeze(
    const yv::cli::PipFreezeArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_dir(global, cwd);
        auto env = detail::discover_pip_environment(args.python, /*allow_system=*/true, work_dir);
        auto sp = env.site_packages();

        for (const auto& dist : sorted_installed(sp)) {
            if (args.exclude_editable && dist.is_editable()) continue;
            if (dist.is_editable()) {
                out << "-e " << dist.path().string() << "\n";
            } else {
                out << dist.name() << "==" << dist.version().to_string() << "\n";
            }
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus pip_list(
    const yv::cli::PipListArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_dir(global, cwd);
        auto env = detail::discover_pip_environment(args.python, /*allow_system=*/true, work_dir);
        auto sp = env.site_packages();

        std::set<std::string> excluded;
        for (const auto& ex : args.exclude) {
            excluded.insert(yv::PackageName::normalize(ex));
        }

        std::vector<yv::dist::InstalledDist> rows;
        for (const auto& dist : sorted_installed(sp)) {
            if (args.editable && !dist.is_editable()) continue;
            if (args.exclude_editable && dist.is_editable()) continue;
            if (excluded.contains(yv::PackageName::normalize(dist.name()))) continue;
            rows.push_back(dist);
        }

        // Если запрошено --outdated — опрашиваем индекс для каждого пакета.
        std::map<std::string, std::string> latest_versions;
        if (args.outdated && !rows.empty()) {
            auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);
            const auto index_locations = detail::build_index_locations(global.index);
            yv::client::RegistryClient client(
                yv::client::BaseClient{}, yv::cache::Cache(cache.root()), index_locations);

            yv::dispatch::BuildDispatchConfig dcfg;
            dcfg.client = &client;
            dcfg.cache = &cache;
            dcfg.interpreter = env.interpreter;
            dcfg.index_locations = index_locations;
            yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
            auto db = dispatch.make_distribution_database();

            std::vector<yv::PackageName> names;
            for (const auto& d : rows) {
                if (auto pn = yv::PackageName::try_parse(d.name())) names.push_back(*pn);
            }
            auto infos = yv::resolve_ops::resolve_latest(names, index_locations, *db);
            for (const auto& info : infos) {
                if (info.latest.has_value()) {
                    latest_versions[info.name.normalized()] = info.latest->to_string();
                }
            }

            std::vector<yv::dist::InstalledDist> outdated_rows;
            for (const auto& d : rows) {
                auto it = latest_versions.find(yv::PackageName::normalize(d.name()));
                if (it != latest_versions.end()) {
                    if (auto lv = yv::Version::try_parse(it->second); lv.has_value() && *lv > d.version()) {
                        outdated_rows.push_back(d);
                    }
                }
            }
            rows = std::move(outdated_rows);
        }

        if (args.format == yv::cli::ListFormat::Json) {
            nlohmann::json arr = nlohmann::json::array();
            for (const auto& d : rows) {
                nlohmann::json obj;
                obj["name"] = d.name();
                obj["version"] = d.version().to_string();
                if (args.outdated) {
                    auto it = latest_versions.find(yv::PackageName::normalize(d.name()));
                    if (it != latest_versions.end()) obj["latest_version"] = it->second;
                }
                arr.push_back(std::move(obj));
            }
            out << arr.dump() << "\n";
            return yv::command_support::ExitStatus::Success;
        }

        if (args.format == yv::cli::ListFormat::Freeze) {
            for (const auto& d : rows) {
                out << d.name() << "==" << d.version().to_string() << "\n";
            }
            return yv::command_support::ExitStatus::Success;
        }

        // Формат Columns (таблица в стиле pip/uv).
        if (rows.empty()) return yv::command_support::ExitStatus::Success;

        std::size_t w_name = std::string("Package").size();
        std::size_t w_ver = std::string("Version").size();
        std::size_t w_lat = std::string("Latest").size();
        for (const auto& d : rows) {
            w_name = std::max(w_name, d.name().size());
            w_ver = std::max(w_ver, d.version().to_string().size());
            if (args.outdated) {
                auto it = latest_versions.find(yv::PackageName::normalize(d.name()));
                if (it != latest_versions.end()) w_lat = std::max(w_lat, it->second.size());
            }
        }

        out << std::left << std::setw(static_cast<int>(w_name)) << "Package" << " "
            << std::setw(static_cast<int>(w_ver)) << "Version";
        if (args.outdated) out << " " << std::setw(static_cast<int>(w_lat)) << "Latest";
        out << "\n";

        out << std::string(w_name, '-') << " " << std::string(w_ver, '-');
        if (args.outdated) out << " " << std::string(w_lat, '-');
        out << "\n";

        for (const auto& d : rows) {
            out << std::left << std::setw(static_cast<int>(w_name)) << d.name() << " "
                << std::setw(static_cast<int>(w_ver)) << d.version().to_string();
            if (args.outdated) {
                auto it = latest_versions.find(yv::PackageName::normalize(d.name()));
                out << " " << std::setw(static_cast<int>(w_lat))
                    << (it != latest_versions.end() ? it->second : "");
            }
            out << "\n";
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus pip_show(
    const yv::cli::PipShowArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        if (args.packages.empty()) {
            err << "error: Please provide a package name or names.\n";
            return yv::command_support::ExitStatus::Failure;
        }

        const fs::path work_dir = detail::effective_dir(global, cwd);
        auto env = detail::discover_pip_environment(args.python, /*allow_system=*/true, work_dir);
        auto sp = env.site_packages();

        // Индекс обратных зависимостей (`Required-by`).
        std::map<std::string, std::set<std::string>> required_by;
        for (const auto& d : sp.iter()) {
            if (auto meta = load_dist_metadata(d); meta.has_value()) {
                for (const auto& req_str : meta->requires_dist) {
                    try {
                        auto r = yv::Requirement::parse(req_str);
                        required_by[yv::PackageName::normalize(r.name)].insert(d.name());
                    } catch (...) {
                    }
                }
            }
        }

        bool found_any = false;
        std::size_t shown = 0;
        for (const auto& query : args.packages) {
            auto pkg_name = yv::PackageName::parse(query);
            auto installed = sp.get_packages(pkg_name);
            if (installed.empty()) {
                err << "warning: Package(s) not found for: " << query << "\n";
                continue;
            }
            found_any = true;
            for (const auto& dist : installed) {
                if (shown++ > 0) out << "---\n";
                auto meta = load_dist_metadata(dist);
                out << "Name: " << dist.name() << "\n";
                out << "Version: " << dist.version().to_string() << "\n";
                if (meta.has_value() && !meta->summary.empty()) {
                    out << "Summary: " << meta->summary << "\n";
                }
                if (meta.has_value() && !meta->home_page.empty()) {
                    out << "Home-page: " << meta->home_page << "\n";
                }
                if (meta.has_value() && !meta->author.empty()) {
                    out << "Author: " << meta->author << "\n";
                }
                if (meta.has_value() && !meta->license.empty()) {
                    out << "License: " << meta->license << "\n";
                }
                out << "Location: " << sp.site_packages_dir().string() << "\n";

                out << "Requires:";
                if (meta.has_value() && !meta->requires_dist.empty()) {
                    std::set<std::string> req_names;
                    for (const auto& rstr : meta->requires_dist) {
                        try {
                            auto r = yv::Requirement::parse(rstr);
                            req_names.insert(r.name);
                        } catch (...) {
                        }
                    }
                    bool first = true;
                    for (const auto& rn : req_names) {
                        out << (first ? " " : ", ") << rn;
                        first = false;
                    }
                }
                out << "\n";

                out << "Required-by:";
                const std::string norm = yv::PackageName::normalize(dist.name());
                if (auto it = required_by.find(norm); it != required_by.end() && !it->second.empty()) {
                    bool first = true;
                    for (const auto& parent : it->second) {
                        out << (first ? " " : ", ") << parent;
                        first = false;
                    }
                }
                out << "\n";
            }
        }
        return found_any ? yv::command_support::ExitStatus::Success
                         : yv::command_support::ExitStatus::Failure;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus pip_tree(
    const yv::cli::PipTreeArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_dir(global, cwd);
        auto env = detail::discover_pip_environment(args.python, /*allow_system=*/true, work_dir);
        auto sp = env.site_packages();

        auto dists = sorted_installed(sp);
        std::map<std::string, std::string> versions;
        std::map<std::string, std::vector<std::string>> deps_map;
        std::map<std::string, std::vector<std::string>> rev_map;
        std::set<std::string> has_parent;

        const auto markers = env.interpreter.markers();
        for (const auto& d : dists) {
            const std::string key = yv::PackageName::normalize(d.name());
            versions[key] = d.version().to_string();
            if (auto meta = load_dist_metadata(d); meta.has_value()) {
                for (const auto& rstr : meta->requires_dist) {
                    try {
                        auto r = yv::Requirement::parse(rstr);
                        if (!r.marker.evaluate(markers, {})) continue;
                        const std::string dep_key = yv::PackageName::normalize(r.name);
                        deps_map[key].push_back(dep_key);
                        rev_map[dep_key].push_back(key);
                        has_parent.insert(dep_key);
                    } catch (...) {
                    }
                }
            }
        }
        for (auto& [_, v] : deps_map) {
            std::sort(v.begin(), v.end());
            v.erase(std::unique(v.begin(), v.end()), v.end());
        }
        for (auto& [_, v] : rev_map) {
            std::sort(v.begin(), v.end());
            v.erase(std::unique(v.begin(), v.end()), v.end());
        }

        std::vector<std::string> roots;
        if (!args.package.empty()) {
            for (const auto& p : args.package) {
                std::string k = yv::PackageName::normalize(p);
                if (versions.contains(k)) roots.push_back(k);
            }
        } else if (args.invert) {
            for (const auto& [k, _] : versions) {
                if (deps_map[k].empty()) roots.push_back(k);
            }
        } else {
            for (const auto& [k, _] : versions) {
                if (!has_parent.contains(k)) roots.push_back(k);
            }
            if (roots.empty()) {
                for (const auto& [k, _] : versions) roots.push_back(k);
            }
        }

        const auto& adj = args.invert ? rev_map : deps_map;
        std::set<std::string> visited_global;

        std::function<void(const std::string&, const std::string&, bool, std::uint32_t, std::set<std::string>&)> dfs;
        dfs = [&](const std::string& pkg, const std::string& prefix, bool is_root,
                  std::uint32_t depth, std::set<std::string>& path) {
            auto vit = versions.find(pkg);
            std::string label = pkg + " v" + (vit != versions.end() ? vit->second : "?");
            const bool dedup = !args.no_dedupe && visited_global.contains(pkg);
            if (dedup) {
                out << label << " (*)\n";
                return;
            }
            out << label << "\n";
            visited_global.insert(pkg);

            if (args.depth.has_value() && depth >= *args.depth) return;
            if (path.contains(pkg)) return;

            auto ait = adj.find(pkg);
            if (ait == adj.end() || ait->second.empty()) return;

            path.insert(pkg);
            const auto& children = ait->second;
            for (std::size_t i = 0; i < children.size(); ++i) {
                const bool last = (i + 1 == children.size());
                out << prefix << (last ? "└── " : "├── ");
                dfs(children[i], prefix + (last ? "    " : "│   "), false, depth + 1, path);
            }
            path.erase(pkg);
            (void)is_root;
        };

        for (const auto& r : roots) {
            std::set<std::string> path;
            dfs(r, "", true, 0, path);
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus pip_check(
    const yv::cli::PipCheckArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_dir(global, cwd);
        auto env = detail::discover_pip_environment(args.python, /*allow_system=*/true, work_dir);
        auto sp = env.site_packages();

        auto diags = sp.diagnostics(env.interpreter.markers());
        if (diags.empty()) {
            if (printer.stderr_enabled()) {
                err << "All installed packages are compatible (" << sp.size() << " checked)\n";
            }
            return yv::command_support::ExitStatus::Success;
        }

        for (const auto& diag : diags) {
            err << diag.to_string() << "\n";
        }
        err << "Found " << diags.size()
            << (diags.size() == 1 ? " incompatibility\n" : " incompatibilities\n");
        return yv::command_support::ExitStatus::Failure;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus pip_debug(
    const yv::cli::PipDebugArgs& /*args*/,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_dir(global, cwd);
        auto env = detail::discover_pip_environment(std::nullopt, /*allow_system=*/true, work_dir);
        const auto& interp = env.interpreter;
        out << "python executable: " << interp.sys_executable.string() << "\n";
        out << "python version: " << (interp.python_full_version.empty() ? interp.python_version : interp.python_full_version) << "\n";
        out << "implementation: " << interp.implementation_name << "\n";
        out << "sys.prefix: " << interp.sys_prefix.string() << "\n";
        out << "site-packages: " << env.layout.scheme.purelib.string() << "\n";
        out << "os: " << interp.os_name << "\n";
        out << "arch: " << interp.platform_machine << "\n";
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus pip_latest(
    const yv::cli::PipLatestArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path work_dir = detail::effective_dir(global, cwd);
        auto env = detail::discover_pip_environment(args.python, /*allow_system=*/true, work_dir);
        auto sp = env.site_packages();
        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);

        const auto index_locations = detail::build_index_locations(global.index);
        yv::client::RegistryClient client(
            yv::client::BaseClient{}, yv::cache::Cache(cache.root()), index_locations);

        yv::dispatch::BuildDispatchConfig dcfg;
        dcfg.client = &client;
        dcfg.cache = &cache;
        dcfg.interpreter = env.interpreter;
        dcfg.index_locations = index_locations;
        yv::dispatch::BuildDispatch dispatch(std::move(dcfg));
        auto db = dispatch.make_distribution_database();

        std::vector<yv::PackageName> names;
        std::map<std::string, std::string> installed_vers;
        for (const auto& d : sorted_installed(sp)) {
            if (auto pn = yv::PackageName::try_parse(d.name())) {
                names.push_back(*pn);
                installed_vers[pn->normalized()] = d.version().to_string();
            }
        }

        auto infos = yv::resolve_ops::resolve_latest(names, index_locations, *db);
        if (args.format == yv::cli::ListFormat::Json) {
            nlohmann::json arr = nlohmann::json::array();
            for (const auto& info : infos) {
                nlohmann::json obj;
                obj["name"] = info.name.as_str();
                obj["installed"] = installed_vers[info.name.normalized()];
                obj["latest"] = info.latest.has_value() ? nlohmann::json(info.latest->to_string())
                                                        : nlohmann::json(nullptr);
                arr.push_back(std::move(obj));
            }
            out << arr.dump(2) << "\n";
            return yv::command_support::ExitStatus::Success;
        }

        for (const auto& info : infos) {
            out << info.name.as_str() << " "
                << installed_vers[info.name.normalized()] << " -> "
                << (info.latest.has_value() ? info.latest->to_string() : "<none>") << "\n";
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus run_pip_command(
    const yv::cli::PipCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    return std::visit(
        [&](const auto& sub) -> yv::command_support::ExitStatus {
            using T = std::decay_t<decltype(sub)>;
            if constexpr (std::is_same_v<T, yv::cli::PipCompileArgs>) {
                return pip_compile(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PipSyncArgs>) {
                return pip_sync(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PipInstallArgs>) {
                return pip_install(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PipUninstallArgs>) {
                return pip_uninstall(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PipFreezeArgs>) {
                return pip_freeze(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PipListArgs>) {
                return pip_list(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PipShowArgs>) {
                return pip_show(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PipTreeArgs>) {
                return pip_tree(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PipCheckArgs>) {
                return pip_check(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PipDebugArgs>) {
                return pip_debug(sub, global, cwd, printer, out, err);
            } else {
                return pip_latest(sub, global, cwd, printer, out, err);
            }
        },
        cmd);
}

} // namespace yv::pip_cmd
