// yv-python-discovery: кэш опроса, обнаружение виртуальных окружений, площадки и сопоставление запросов
// Паритет с upstream crates/uv-python-discovery (virtualenv_discovery.rs, discovery.rs)

#include "yv/python_discovery.hpp"

#include "yv/fs.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>

namespace yv::python {

// ============================================================================
// ProbeCache
// ============================================================================

std::optional<Interpreter> ProbeCache::probe(
    const std::filesystem::path& executable,
    PythonSource source) {
    auto canon = canonicalize_executable(executable).string();
    {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = cache_.find(canon);
        if (it != cache_.end()) {
            // При попадании в кэш сохраняем источник и исходный путь запроса (например, симлинк).
            auto out = it->second;
            if (out.has_value()) {
                out->source = source;
                out->sys_executable = executable;
            }
            return out;
        }
    }

    std::optional<Interpreter> result;
    auto queried = Interpreter::query(executable, source);
    if (auto* interp = std::get_if<Interpreter>(&queried)) {
        result = std::move(*interp);
    }

    {
        std::lock_guard<std::mutex> lock(mu_);
        cache_[canon] = result;
    }
    return result;
}

bool ProbeCache::contains(const std::filesystem::path& executable) const {
    auto canon = canonicalize_executable(executable).string();
    std::lock_guard<std::mutex> lock(mu_);
    return cache_.find(canon) != cache_.end();
}

void ProbeCache::clear() {
    std::lock_guard<std::mutex> lock(mu_);
    cache_.clear();
}

ProbeCache& global_probe_cache() {
    static ProbeCache instance;
    return instance;
}

// ============================================================================
// Обнаружение виртуальных окружений
// ============================================================================

bool is_virtualenv(const std::filesystem::path& path) {
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec) && !ec) {
        if (is_virtualenv_dir(path)) return true;
        // Проверить, есть ли bin/python или Scripts/python.exe внутри
        if (std::filesystem::exists(path / "bin" / "python", ec) ||
            std::filesystem::exists(path / "bin" / "python3", ec) ||
            std::filesystem::exists(path / "Scripts" / "python.exe", ec)) {
            // Дополнительно проверить наличие питон-структуры (pyvenv.cfg или lib/python*)
            if (is_virtualenv_dir(path)) return true;
        }
        return false;
    }
    // Может быть передан путь к бинарнику или pyvenv.cfg
    if (path.filename() == "pyvenv.cfg") {
        return std::filesystem::is_regular_file(path, ec) && !ec;
    }
    return find_virtualenv_root(path).has_value();
}

std::optional<std::filesystem::path> find_venv_site_packages(
    const std::filesystem::path& venv_dir) {
    // Попробовать версию из pyvenv.cfg
    if (auto ver = virtualenv_version_from_cfg(venv_dir)) {
        if (auto sp = yv::python::find_venv_site_packages(venv_dir, *ver)) {
            return sp;
        }
    }
    // Fallback: поиск по шаблону lib/python*/site-packages
    std::error_code ec;
    for (const auto& lib_name : {"lib", "lib64"}) {
        auto lib_dir = venv_dir / lib_name;
        if (!std::filesystem::is_directory(lib_dir, ec) || ec) continue;
        for (const auto& entry : std::filesystem::directory_iterator(lib_dir, ec)) {
            if (ec) break;
            if (!entry.is_directory(ec) || ec) continue;
            auto name = entry.path().filename().string();
            if (name.rfind("python", 0) == 0) {
                auto sp = entry.path() / "site-packages";
                if (std::filesystem::is_directory(sp, ec) && !ec) {
                    return sp;
                }
            }
        }
    }
#if defined(_WIN32)
    auto win_sp = venv_dir / "Lib" / "site-packages";
    if (std::filesystem::is_directory(win_sp, ec) && !ec) {
        return win_sp;
    }
#endif
    return std::nullopt;
}

std::optional<std::filesystem::path> virtualenv_python_executable(
    const std::filesystem::path& venv_dir) {
    std::error_code ec;
#if defined(_WIN32)
    std::vector<std::filesystem::path> candidates = {
        venv_dir / "Scripts" / "python.exe",
        venv_dir / "Scripts" / "python3.exe",
    };
#else
    std::vector<std::filesystem::path> candidates = {
        venv_dir / "bin" / "python",
        venv_dir / "bin" / "python3",
        venv_dir / "bin" / "python3.13",
        venv_dir / "bin" / "python3.12",
        venv_dir / "bin" / "python3.11",
        venv_dir / "bin" / "python3.10",
    };
#endif
    for (const auto& c : candidates) {
        if (std::filesystem::exists(c, ec) && !ec) {
            return c;
        }
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> find_project_virtualenv(
    const std::filesystem::path& working_dir) {
    std::error_code ec;
    auto dir = std::filesystem::weakly_canonical(working_dir, ec);
    if (ec || dir.empty()) {
        dir = std::filesystem::absolute(working_dir, ec);
    }
    if (dir.empty()) return std::nullopt;

    // Обход вверх по дереву каталогов в поисках .venv / venv / env
    auto current = dir;
    while (!current.empty()) {
        for (const char* name : {".venv", "venv", "env"}) {
            auto candidate = current / name;
            if (is_virtualenv(candidate)) {
                return candidate;
            }
        }
        auto parent = current.parent_path();
        if (parent == current || parent.empty()) break;
        current = parent;
    }
    return std::nullopt;
}

// ============================================================================
// DiscoveryVenue фабрики
// ============================================================================

DiscoveryVenue DiscoveryVenue::provided_path(std::filesystem::path p) {
    return DiscoveryVenue{VenueKind::ProvidedPath, std::move(p), PythonSource::ProvidedPath};
}

DiscoveryVenue DiscoveryVenue::managed(std::filesystem::path root) {
    return DiscoveryVenue{VenueKind::Managed, std::move(root), PythonSource::Managed};
}

DiscoveryVenue DiscoveryVenue::active_virtualenv(std::filesystem::path dir) {
    return DiscoveryVenue{VenueKind::ActiveVirtualEnv, std::move(dir),
                          PythonSource::ActiveEnvironment};
}

DiscoveryVenue DiscoveryVenue::conda_prefix(std::filesystem::path dir) {
    return DiscoveryVenue{VenueKind::CondaPrefix, std::move(dir), PythonSource::CondaPrefix};
}

DiscoveryVenue DiscoveryVenue::discovered_virtualenv(std::filesystem::path dir) {
    return DiscoveryVenue{VenueKind::DiscoveredVirtualEnv, std::move(dir),
                          PythonSource::DiscoveredEnvironment};
}

DiscoveryVenue DiscoveryVenue::search_path() {
    return DiscoveryVenue{VenueKind::SearchPath, {}, PythonSource::SearchPath};
}

DiscoveryVenue DiscoveryVenue::system_paths() {
    return DiscoveryVenue{VenueKind::SystemPaths, {}, PythonSource::SearchPath};
}

DiscoveryVenue DiscoveryVenue::windows_registry() {
    return DiscoveryVenue{VenueKind::WindowsRegistry, {}, PythonSource::Registry};
}

// ============================================================================
// Сопоставление интерпретатора с PythonRequest
// ============================================================================

std::optional<ImplementationName> interpreter_implementation_name(const Interpreter& interp) {
    std::string lower = interp.implementation_name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "cpython" || lower == "cp") return ImplementationName::CPython;
    if (lower == "pypy" || lower == "pp") return ImplementationName::PyPy;
    if (lower == "graalpy" || lower == "gp") return ImplementationName::GraalPy;
    if (lower == "pyodide") return ImplementationName::Pyodide;
    return std::nullopt;
}

bool interpreter_matches_request(const Interpreter& interp, const PythonRequest& request) {
    PythonVersion ver = interp.version();
    auto impl = interpreter_implementation_name(interp);

    switch (request.kind()) {
        case PythonRequest::Kind::Default:
        case PythonRequest::Kind::Any:
            return true;

        case PythonRequest::Kind::Version: {
            if (!request.version_request().matches_version(ver)) return false;
            // Проверка variant (free-threaded / debug)
            if (auto var = request.version_request().get_variant()) {
                if (*var == PythonVariant::Freethreaded && !interp.gil_disabled) return false;
                if (*var == PythonVariant::Debug && !interp.debug_enabled) return false;
                if (*var == PythonVariant::Default && interp.gil_disabled &&
                    !ver.is_free_threaded_default()) {
                    // Не исключаем строго, если запрошена явная major/minor без variant?
                    // По паритету с uv: Default не матчит free-threaded, если не 3.15+
                    return false;
                }
            } else if (interp.gil_disabled && !ver.is_free_threaded_default()) {
                // По умолчанию (без явного variant) free-threaded интерпретатор не подходит
                // если запрос явно задаёт версию и не является freethreaded
                if (request.version_request().get_major().has_value()) {
                    return false;
                }
            }
            return true;
        }

        case PythonRequest::Kind::Implementation: {
            if (!impl) return false;
            return *impl == request.implementation();
        }

        case PythonRequest::Kind::ImplementationVersion: {
            const auto& [req_impl, req_ver] = request.implementation_version();
            if (!impl || *impl != req_impl) return false;
            return req_ver.matches_version(ver);
        }

        case PythonRequest::Kind::Key: {
            const auto& dl_req = request.key();
            // Построить ключ из обнаруженного интерпретатора
            LenientImplementationName lenient_impl(
                impl ? LenientImplementationName::known(*impl)
                     : LenientImplementationName::unknown(interp.implementation_name));
            platform::Platform plat;
            auto host_plat = platform::Platform::from_env();
            if (auto* p = std::get_if<platform::Platform>(&host_plat)) {
                plat = *p;
            }
            PythonVariant variant = PythonVariant::Default;
            if (interp.gil_disabled) variant = PythonVariant::Freethreaded;
            else if (interp.debug_enabled) variant = PythonVariant::Debug;
            PythonInstallationKey key = PythonInstallationKey::from_version(
                lenient_impl, ver, plat, variant);
            return dl_req.satisfied_by_key(key);
        }

        case PythonRequest::Kind::ExecutableName: {
            auto exe_name = request.executable_name_value();
            std::string base = interp.sys_executable.filename().string();
            if (base == exe_name) return true;
            // Проверка по сгенерированным именам VersionRequest для свободной формы
            if (exe_name.find('.') != std::string::npos) {
                // Версионное имя вида python3.12 / pypy3.10 / graalpy
                std::string ver_part = std::to_string(interp.python_major) + "." +
                                       std::to_string(interp.python_minor);
                if (base.find(ver_part) != std::string::npos) {
                    if (exe_name.rfind("python", 0) == 0 &&
                        (interp.implementation_name == "cpython" || interp.implementation_name.empty())) {
                        return true;
                    }
                    if (exe_name.rfind("pypy", 0) == 0 && interp.implementation_name == "pypy") {
                        return true;
                    }
                    if (exe_name.rfind("graalpy", 0) == 0 && interp.implementation_name == "graalpy") {
                        return true;
                    }
                }
            }
            // Попробовать распарсить имя как VersionRequest
            if (auto parsed = VersionRequest::parse(exe_name);
                std::holds_alternative<VersionRequest>(parsed)) {
                const auto& vr = std::get<VersionRequest>(parsed);
                return vr.matches_version(ver);
            }
            return false;
        }

        case PythonRequest::Kind::Directory: {
            auto canon_dir = canonicalize_executable(request.path());
            auto canon_exe = canonicalize_executable(interp.sys_executable);
            auto canon_prefix = canonicalize_executable(interp.sys_prefix);
            if (canon_prefix == canon_dir) return true;
            if (canon_exe.parent_path() == canon_dir) return true;
            // Догоняем сравнение корня: path/bin/python
            if (auto exe_in_dir = virtualenv_python_executable(request.path())) {
                return canonicalize_executable(*exe_in_dir) == canon_exe;
            }
            return false;
        }

        case PythonRequest::Kind::File: {
            auto req_exe = canonicalize_executable(request.path());
            auto got_exe = canonicalize_executable(interp.sys_executable);
            return req_exe == got_exe;
        }
    }
    return false;
}

} // namespace yv::python
