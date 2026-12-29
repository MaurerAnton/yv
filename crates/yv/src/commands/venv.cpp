// Встроенная команда `yv venv` (создание виртуального окружения через yv-virtualenv).

#include "builtin_commands.hpp"

#include "yv/python_discovery.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/version.hpp"
#include "yv/virtualenv.hpp"

#include <filesystem>
#include <ostream>
#include <string>

namespace yv::app {

namespace fs = std::filesystem;

namespace {

/// Подобрать интерпретатор Python для `yv venv`.
yv::python::Interpreter select_venv_python(const std::optional<std::string>& req,
                                           const fs::path& work_dir) {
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
        auto found = yv::python::ExecutableQuery::from_request(parsed)
                         .with_working_directory(work_dir)
                         .perform();
        if (auto* interp = std::get_if<yv::python::Interpreter>(&found)) {
            return *interp;
        }
        throw std::runtime_error("Failed to find Python interpreter matching `" + *req + "`");
    }

    auto def = yv::python::Interpreter::find_default_python();
    if (!def.has_value()) {
        throw std::runtime_error("No Python interpreter found on the system");
    }
    return *def;
}

} // namespace

yv::command_support::ExitStatus run_venv(
    const yv::cli::VenvArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& /*out*/,
    std::ostream& err) {
    try {
        const fs::path work_dir = global.directory.has_value()
                                      ? (global.directory->is_absolute()
                                             ? *global.directory
                                             : (cwd / *global.directory))
                                      : cwd;

        fs::path target = args.path.has_value()
                              ? (args.path->is_absolute() ? *args.path : (work_dir / *args.path))
                              : (work_dir / ".venv");
        target = target.lexically_normal();

        auto interp = select_venv_python(args.python, work_dir);

        yv::virtualenv::VenvCreateOptions opts;
        opts.location = target;
        opts.python_executable = interp.sys_executable;
        opts.system_site_packages = args.system_site_packages;
        opts.relocatable = args.relocatable;
        opts.clear = args.clear;
        opts.allow_existing = args.allow_existing;
        if (args.allow_existing) {
            opts.on_existing = yv::virtualenv::OnExisting::allow();
        } else if (args.clear) {
            opts.on_existing = yv::virtualenv::OnExisting::remove();
        }
        if (args.prompt.has_value()) {
            opts.prompt = (*args.prompt == ".")
                              ? yv::virtualenv::Prompt::current_directory_name()
                              : yv::virtualenv::Prompt::static_text(*args.prompt);
        }

        if (printer.stderr_enabled()) {
            const std::string impl =
                interp.implementation_name.empty() ? "cpython" : interp.implementation_name;
            const std::string ver =
                interp.python_full_version.empty() ? interp.python_version : interp.python_full_version;
            err << "Using " << impl << " " << ver
                << " interpreter at: " << interp.sys_executable.string() << "\n";
            err << "Creating virtual environment at: " << target.string() << "\n";
        }

        auto venv = yv::virtualenv::create_venv(opts);
        if (printer.stderr_enabled()) {
            err << "Activate with: source " << (venv.root() / "bin" / "activate").string() << "\n";
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

} // namespace yv::app
