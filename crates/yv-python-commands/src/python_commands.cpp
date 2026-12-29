// yv-python-commands: реализация команд управления интерпретаторами Python (`yv python ...`).

#include "yv/python_commands.hpp"

#include "yv/dirs.hpp"
#include "yv/fs.hpp"
#include "yv/python.hpp"
#include "yv/python_discovery.hpp"
#include "yv/tool/shell_path.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <ostream>
#include <set>
#include <string>
#include <vector>

namespace yv::python_cmd {

namespace fs = std::filesystem;

namespace {

/// Преобразовать глобальное предпочтение CLI в `yv::python::PythonPreference`.
yv::python::PythonPreference resolve_preference(const yv::cli::GlobalArgs& global) {
    if (global.managed_python) return yv::python::PythonPreference::OnlyManaged;
    if (global.no_managed_python) return yv::python::PythonPreference::OnlySystem;
    if (global.python_preference.has_value()) {
        switch (*global.python_preference) {
            case yv::cli::PythonPreference::OnlyManaged:
                return yv::python::PythonPreference::OnlyManaged;
            case yv::cli::PythonPreference::Managed:
                return yv::python::PythonPreference::Managed;
            case yv::cli::PythonPreference::System:
                return yv::python::PythonPreference::System;
            case yv::cli::PythonPreference::OnlySystem:
                return yv::python::PythonPreference::OnlySystem;
        }
    }
    return yv::python::PythonPreference::Managed;
}

/// Преобразовать политику скачивания CLI в `yv::python::PythonDownloads`.
yv::python::PythonDownloads resolve_downloads(const yv::cli::GlobalArgs& global) {
    if (global.offline) return yv::python::PythonDownloads::Never;
    switch (global.python_downloads) {
        case yv::cli::PythonDownloads::Automatic:
            return yv::python::PythonDownloads::Automatic;
        case yv::cli::PythonDownloads::Manual:
            return yv::python::PythonDownloads::Manual;
        case yv::cli::PythonDownloads::Never:
            return yv::python::PythonDownloads::Never;
    }
    return yv::python::PythonDownloads::Automatic;
}

/// Определить рабочий каталог команды с учётом `-C/--directory`.
fs::path effective_dir(const yv::cli::GlobalArgs& global, const fs::path& cwd) {
    if (global.directory.has_value() && !global.directory->empty()) {
        return global.directory->is_absolute() ? *global.directory : (cwd / *global.directory);
    }
    return cwd;
}

/// Форматировать ключ интерпретатора (например, `cpython-3.12.3-linux-x86_64-gnu`).
std::string format_interpreter_key(const yv::python::Interpreter& interp) {
    std::string impl = interp.implementation_name.empty() ? "cpython" : interp.implementation_name;
    std::string ver = interp.python_full_version.empty() ? interp.python_version : interp.python_full_version;
    std::string os = interp.os_name.empty() ? "linux" : interp.os_name;
    if (os == "posix") os = "linux";
    std::string arch = interp.platform_machine.empty() ? "x86_64" : interp.platform_machine;
    return impl + "-" + ver + "-" + os + "-" + arch;
}

} // namespace

yv::command_support::ExitStatus python_list(
    const yv::cli::PythonListArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        auto pref = resolve_preference(global);
        if (args.managed_python) pref = yv::python::PythonPreference::OnlyManaged;
        if (args.system) pref = yv::python::PythonPreference::OnlySystem;

        auto discovery = yv::python::PythonDiscovery::from_settings_or_default(
            pref,
            resolve_downloads(global),
            yv::python::EnvironmentPreference::Any,
            std::nullopt,
            std::nullopt,
            effective_dir(global, cwd));

        struct Row {
            std::string key;
            std::string version;
            std::string implementation;
            std::string os;
            std::string arch;
            std::optional<std::string> path;
            std::optional<std::string> url;
            bool managed{false};
        };

        std::vector<Row> rows;
        std::set<std::string> seen_paths;

        // 1. Локально установленные интерпретаторы (если не --only-downloads).
        if (!args.only_downloads) {
            auto installed = discovery.find_all();
            for (const auto& interp : installed) {
                std::string p = interp.sys_executable.string();
                if (!seen_paths.insert(p).second) continue;
                Row r;
                r.key = format_interpreter_key(interp);
                r.version = interp.python_full_version.empty() ? interp.python_version : interp.python_full_version;
                r.implementation = interp.implementation_name.empty() ? "cpython" : interp.implementation_name;
                r.os = interp.os_name;
                r.arch = interp.platform_machine;
                r.path = p;
                r.managed = yv::python::source_is_managed(interp.source);
                rows.push_back(std::move(r));
            }
        }

        // 2. Доступные управляемые загрузки (если не --only-installed).
        if (!args.only_installed && !args.system) {
            yv::python::PythonManager mgr;
            auto downloads = mgr.list_available(args.all_versions || args.all);
            std::set<std::string> seen_minor;
            for (const auto& dl : downloads) {
                std::string minor_key = std::to_string(dl.version.major) + "." +
                                        std::to_string(dl.version.minor);
                if (!args.all_versions && !args.all && !seen_minor.insert(minor_key).second) {
                    continue;
                }
                Row r;
                r.version = dl.version.to_string();
                r.implementation = "cpython";
                r.os = dl.os;
                r.arch = dl.arch;
                r.key = r.implementation + "-" + r.version + "-" + r.os + "-" + r.arch;
                r.url = dl.url;
                r.managed = true;
                rows.push_back(std::move(r));
            }
        }

        const bool as_json = args.output_format.has_value() && *args.output_format == "json";
        if (as_json) {
            nlohmann::json arr = nlohmann::json::array();
            for (const auto& r : rows) {
                nlohmann::json item;
                item["key"] = r.key;
                item["version"] = r.version;
                item["implementation"] = r.implementation;
                item["os"] = r.os;
                item["arch"] = r.arch;
                item["path"] = r.path.has_value() ? nlohmann::json(*r.path) : nlohmann::json(nullptr);
                item["url"] = r.url.has_value() ? nlohmann::json(*r.url) : nlohmann::json(nullptr);
                item["managed"] = r.managed;
                arr.push_back(std::move(item));
            }
            out << arr.dump(2) << "\n";
            return yv::command_support::ExitStatus::Success;
        }

        // Табличный текстовый вывод в стиле `uv python list`.
        std::size_t max_key = 0;
        for (const auto& r : rows) {
            max_key = std::max(max_key, r.key.size());
        }
        for (const auto& r : rows) {
            out << std::left << std::setw(static_cast<int>(max_key + 4)) << r.key;
            if (r.path.has_value()) {
                out << *r.path;
            } else if (args.show_urls && r.url.has_value()) {
                out << *r.url;
            } else {
                out << "<download available>";
            }
            out << "\n";
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus python_install(
    const yv::cli::PythonInstallArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& /*cwd*/,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        if (global.offline) {
            err << "error: Cannot install Python in offline mode\n";
            return yv::command_support::ExitStatus::Failure;
        }

        yv::python::PythonManager mgr;
        std::vector<std::string> targets = args.version;
        if (targets.empty()) {
            targets.push_back("3.12");
        }

        for (const auto& spec : targets) {
            if (printer.stderr_enabled()) {
                err << "Installing Python " << spec << "...\n";
            }
            yv::python::LegacyPythonRequest req(spec);
            auto installed = mgr.install(req);
            if (!installed.has_value()) {
                err << "error: Failed to install Python `" << spec << "`\n";
                return yv::command_support::ExitStatus::Failure;
            }
            if (printer.stderr_enabled()) {
                err << "Installed Python " << installed->version.to_string()
                    << " at " << installed->executable << "\n";
            }
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus python_find(
    const yv::cli::PythonFindArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path dir = effective_dir(global, cwd);
        yv::python::PythonRequest req;
        if (!args.request.empty() && !args.request[0].empty()) {
            req = yv::python::PythonRequest::parse(args.request[0]);
        } else {
            // Проверяем .python-version в текущей директории.
            fs::path pv_file = dir / ".python-version";
            std::error_code ec;
            if (fs::is_regular_file(pv_file, ec)) {
                std::ifstream in(pv_file);
                std::string line;
                while (std::getline(in, line)) {
                    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
                    if (!line.empty() && line[0] != '#') {
                        req = yv::python::PythonRequest::parse(line);
                        break;
                    }
                }
            }
        }

        auto discovery = yv::python::PythonDiscovery::from_settings_or_default(
            resolve_preference(global),
            yv::python::PythonDownloads::Never,
            yv::python::EnvironmentPreference::Any,
            std::nullopt,
            std::nullopt,
            dir);

        auto res = discovery.find(req);
        if (auto* interp = std::get_if<yv::python::Interpreter>(&res)) {
            out << interp->sys_executable.string() << "\n";
            return yv::command_support::ExitStatus::Success;
        }
        const auto& derr = std::get<yv::python::DiscoveryError>(res);
        err << "error: " << derr.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus python_pin(
    const yv::cli::PythonPinArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path dir = effective_dir(global, cwd);
        const fs::path pin_file = dir / ".python-version";

        // Если запрос не передан — вывести текущий пин из `.python-version`.
        if (args.request.empty()) {
            std::error_code ec;
            if (!fs::is_regular_file(pin_file, ec)) {
                err << "error: No `.python-version` file found in `" << dir.string() << "`\n";
                return yv::command_support::ExitStatus::Failure;
            }
            std::ifstream in(pin_file);
            std::string line;
            while (std::getline(in, line)) {
                if (!line.empty() && line[0] != '#') {
                    out << line << "\n";
                    return yv::command_support::ExitStatus::Success;
                }
            }
            err << "error: `.python-version` file is empty\n";
            return yv::command_support::ExitStatus::Failure;
        }

        // Проверяем валидность запроса перед записью.
        (void)yv::python::PythonRequest::parse(args.request);
        const bool existed = fs::exists(pin_file);
        yv::fs_util::write_atomic(pin_file, args.request + "\n");
        out << (existed ? "Updated `" : "Pinned `") << pin_file.string()
            << "` to `" << args.request << "`\n";
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus python_dir(
    const yv::cli::PythonCacheDirArgs& /*args*/,
    const yv::cli::GlobalArgs& /*global*/,
    const fs::path& /*cwd*/,
    const yv::command_support::Printer& /*printer*/,
    std::ostream& out,
    std::ostream& err) {
    try {
        fs::path root = yv::dirs::user_python_dir().value_or(yv::python::PythonManager::install_root());
        out << root.string() << "\n";
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus python_uninstall(
    const yv::cli::PythonUninstallArgs& args,
    const yv::cli::GlobalArgs& /*global*/,
    const fs::path& /*cwd*/,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        yv::python::PythonManager mgr;
        auto installed = mgr.list_installed();
        if (args.all) {
            std::size_t removed = 0;
            for (const auto& inst : installed) {
                if (mgr.uninstall(inst.version)) {
                    ++removed;
                    if (printer.stderr_enabled()) {
                        err << "Uninstalled Python " << inst.version.to_string() << "\n";
                    }
                }
            }
            if (removed == 0 && printer.stderr_enabled()) {
                err << "No managed Python installations found\n";
            }
            return yv::command_support::ExitStatus::Success;
        }

        if (args.version.empty()) {
            err << "error: Provide at least one Python version to uninstall or pass `--all`\n";
            return yv::command_support::ExitStatus::Failure;
        }

        for (const auto& spec : args.version) {
            auto parsed = yv::python::LegacyPythonVersion::parse(spec);
            if (!parsed.has_value()) {
                err << "error: Invalid Python version `" << spec << "`\n";
                return yv::command_support::ExitStatus::Failure;
            }
            if (!mgr.uninstall(*parsed)) {
                err << "error: Managed Python `" << spec << "` is not installed\n";
                return yv::command_support::ExitStatus::Failure;
            }
            if (printer.stderr_enabled()) {
                err << "Uninstalled Python " << parsed->to_string() << "\n";
            }
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus python_upgrade(
    const yv::cli::PythonUpgradeArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    yv::cli::PythonInstallArgs inst_args;
    inst_args.version = args.version;
    inst_args.reinstall = true;
    return python_install(inst_args, global, cwd, printer, out, err);
}

yv::command_support::ExitStatus python_update_shell(
    const yv::cli::PythonUpdateShellArgs& /*args*/,
    const yv::cli::GlobalArgs& /*global*/,
    const fs::path& /*cwd*/,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        fs::path bin_dir = yv::dirs::user_executable_directory().value_or(
            yv::dirs::home() / ".local" / "bin");
        auto res = yv::tool::update_shell_path(bin_dir);
        if (printer.stderr_enabled()) {
            if (res.modified_files.empty()) {
                err << "`" << bin_dir.string() << "` is already on PATH\n";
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

yv::command_support::ExitStatus run_python_command(
    const yv::cli::PythonCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    return std::visit(
        [&](const auto& sub) -> yv::command_support::ExitStatus {
            using T = std::decay_t<decltype(sub)>;
            if constexpr (std::is_same_v<T, yv::cli::PythonListArgs>) {
                return python_list(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PythonInstallArgs>) {
                return python_install(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PythonFindArgs>) {
                return python_find(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PythonPinArgs>) {
                return python_pin(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PythonCacheDirArgs>) {
                return python_dir(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PythonUninstallArgs>) {
                return python_uninstall(sub, global, cwd, printer, out, err);
            } else if constexpr (std::is_same_v<T, yv::cli::PythonUpgradeArgs>) {
                return python_upgrade(sub, global, cwd, printer, out, err);
            } else {
                return python_update_shell(sub, global, cwd, printer, out, err);
            }
        },
        cmd);
}

} // namespace yv::python_cmd
