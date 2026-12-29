// yv-environment-operations: PythonEnvironment, ProjectEnvironment, ScriptEnvironment, EphemeralEnvironment.

#include "yv/environment_operations.hpp"

#include "yv/cache_key.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <system_error>

namespace yv::env_ops {

namespace fs = std::filesystem;

namespace {

std::optional<std::string> get_env_non_empty(const char* key) {
    const char* v = std::getenv(key);
    if (!v || v[0] == '\0') return std::nullopt;
    return std::string(v);
}

/// Проверить, совместим ли существующий интерпретатор окружения с `requires_python` и базовой версией.
bool is_environment_compatible(const yv::python::Interpreter& existing,
                               const yv::python::Interpreter& base,
                               const std::optional<std::string>& requires_python) {
    if (existing.python_major != base.python_major ||
        existing.python_minor != base.python_minor) {
        return false;
    }
    if (requires_python.has_value() && !requires_python->empty()) {
        if (auto rp = yv::dist::RequiresPython::try_from_str(*requires_python)) {
            if (!rp->spec().contains(existing.implementation_version_pep440())) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

yv::install::Layout PythonEnvironment::layout_from_interpreter(
    const yv::python::Interpreter& interp) {
    yv::install::Layout layout;
    layout.sys_executable = interp.sys_executable;
    layout.os_name = interp.os_name.empty() ? "posix" : interp.os_name;
    layout.python_version = {interp.python_major, interp.python_minor};
    layout.scheme.purelib = !interp.purelib.empty() ? interp.purelib : interp.scheme.purelib;
    layout.scheme.platlib = !interp.platlib.empty() ? interp.platlib : interp.scheme.platlib;
    layout.scheme.scripts = !interp.scripts.empty() ? interp.scripts : interp.scheme.scripts;
    layout.scheme.data = !interp.data.empty() ? interp.data : interp.scheme.data;
    layout.scheme.include = !interp.include.empty() ? interp.include : interp.scheme.include;
    layout.scheme.headers = layout.scheme.include;
    return layout;
}

PythonEnvironment PythonEnvironment::from_root(const fs::path& venv_root) {
    auto py_opt = yv::python::virtualenv_python_executable(venv_root);
    if (!py_opt.has_value()) {
        throw EnvironmentError(
            EnvironmentError::Kind::InterpreterNotFound,
            "No Python executable found inside virtual environment `" + venv_root.string() + "`");
    }

    auto queried = yv::python::Interpreter::query(
        *py_opt, yv::python::PythonSource::DiscoveredEnvironment);
    if (auto* err = std::get_if<yv::python::InterpreterError>(&queried)) {
        throw EnvironmentError(
            EnvironmentError::Kind::InterpreterNotFound,
            "Failed to query interpreter in `" + venv_root.string() + "`: " + err->what());
    }

    PythonEnvironment env;
    env.root = venv_root;
    env.interpreter = std::get<yv::python::Interpreter>(std::move(queried));
    env.layout = layout_from_interpreter(env.interpreter);
    return env;
}

PythonEnvironment PythonEnvironment::create_or_reuse(
    const fs::path& venv_root,
    const yv::python::Interpreter& base_interpreter,
    const std::optional<std::string>& requires_python,
    const yv::virtualenv::Prompt& prompt,
    bool clear,
    bool system_site_packages,
    bool relocatable) {
    std::error_code ec;
    if (!clear && yv::python::is_valid_virtualenv_root(venv_root)) {
        try {
            auto existing = from_root(venv_root);
            if (is_environment_compatible(existing.interpreter, base_interpreter, requires_python)) {
                return existing;
            }
        } catch (...) {
            // Битое окружение — пересоздаём ниже.
        }
    }

    yv::virtualenv::VenvCreateOptions opts;
    opts.location = venv_root;
    opts.python_executable = base_interpreter.sys_executable;
    opts.prompt = prompt;
    opts.system_site_packages = system_site_packages;
    opts.relocatable = relocatable;
    opts.clear = true;
    opts.on_existing = yv::virtualenv::OnExisting::remove(
        yv::virtualenv::RemovalReason::managed_environment());

    try {
        (void)yv::virtualenv::VirtualEnvironment::create(opts);
    } catch (const std::exception& e) {
        throw EnvironmentError(
            EnvironmentError::Kind::VenvCreationFailed,
            "Failed to create virtual environment at `" + venv_root.string() + "`: " + e.what());
    }

    return from_root(venv_root);
}

yv::installer::SitePackages PythonEnvironment::site_packages() const {
    if (!layout.scheme.purelib.empty()) {
        return yv::installer::SitePackages::from_site_packages_dir(layout.scheme.purelib);
    }
    return yv::installer::SitePackages::from_environment(root);
}

PythonEnvironment get_or_init_project_environment(
    const yv::workspace::Workspace& workspace,
    const yv::python::Interpreter& base_interpreter,
    const ProjectEnvironmentOptions& options) {
    fs::path venv_path;
    if (options.explicit_path.has_value() && !options.explicit_path->empty()) {
        venv_path = *options.explicit_path;
    } else if (options.active) {
        if (auto active = get_env_non_empty("VIRTUAL_ENV"); active.has_value()) {
            venv_path = fs::path(*active);
        } else {
            venv_path = workspace.root() / ".venv";
        }
    } else if (auto env_proj = get_env_non_empty("UV_PROJECT_ENVIRONMENT"); env_proj.has_value()) {
        fs::path p(*env_proj);
        venv_path = p.is_absolute() ? p : (workspace.root() / p);
    } else {
        venv_path = workspace.root() / ".venv";
    }

    auto prompt = yv::virtualenv::Prompt::static_text(workspace.root().filename().string());
    return PythonEnvironment::create_or_reuse(
        venv_path,
        base_interpreter,
        workspace.pyproject_toml().requires_python(),
        prompt,
        options.clear,
        options.system_site_packages,
        options.relocatable);
}

PythonEnvironment get_or_init_script_environment(
    const yv::scripts::Pep723Script& script,
    const yv::python::Interpreter& base_interpreter,
    const yv::cache::Cache& cache,
    bool clear) {
    yv::cache_key::CacheKeyHasher hasher;
    hasher.write_str("pep723-script");
    hasher.write_str(script.path.lexically_normal().generic_string());
    hasher.write_str(script.metadata.raw);
    hasher.write_str(base_interpreter.sys_executable.generic_string());
    hasher.write_str(base_interpreter.python_full_version);
    std::ostringstream key_oss;
    key_oss << std::hex << std::setw(16) << std::setfill('0') << hasher.finish();
    const std::string key = key_oss.str();

    fs::path env_root = cache.bucket(yv::cache::CacheBucket::Environments) /
                        ("script-" + key);
    std::optional<std::string> req_py = script.metadata.requires_python;
    if (!req_py.has_value() && !script.metadata.python_version.empty()) {
        req_py = script.metadata.python_version;
    }
    return PythonEnvironment::create_or_reuse(
        env_root,
        base_interpreter,
        req_py,
        yv::virtualenv::Prompt::static_text(script.path.stem().string()),
        clear);
}

PythonEnvironment get_or_init_ephemeral_environment(
    const std::vector<std::string>& with_requirements,
    const yv::python::Interpreter& base_interpreter,
    const yv::cache::Cache& cache,
    bool clear) {
    std::vector<std::string> sorted_reqs = with_requirements;
    std::sort(sorted_reqs.begin(), sorted_reqs.end());

    yv::cache_key::CacheKeyHasher hasher;
    hasher.write_str("ephemeral");
    hasher.write_str(base_interpreter.sys_executable.generic_string());
    hasher.write_str(base_interpreter.python_full_version);
    for (const auto& r : sorted_reqs) {
        hasher.write_str(r);
    }
    std::ostringstream key_oss;
    key_oss << std::hex << std::setw(16) << std::setfill('0') << hasher.finish();
    const std::string key = key_oss.str();

    fs::path env_root = cache.bucket(yv::cache::CacheBucket::Environments) /
                        ("ephemeral-" + key);
    return PythonEnvironment::create_or_reuse(
        env_root,
        base_interpreter,
        std::nullopt,
        yv::virtualenv::Prompt::none(),
        clear);
}

} // namespace yv::env_ops
