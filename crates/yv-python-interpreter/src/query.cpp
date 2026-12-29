// yv-python-interpreter: реальный опрос интерпретаторов через subprocess и поиск
// Паритет с upstream crates/uv-python-interpreter/src/interpreter.rs
// Требование: ZERO std::system / ZERO popen — только yv::unix_util::run_subprocess.

#include "yv/python_interpreter.hpp"

#include "yv/unix.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace yv::python {

namespace {

// Встроенный Python-скрипт интроспекции (выводит один JSON-объект)
const char* kIntrospectScript = R"PY(
import json, os, platform, sys, sysconfig
try:
    import _manylinux
    manylinux = {
        "glibc_version": list(_manylinux.get_glibc_version()) if hasattr(_manylinux, "get_glibc_version") else None,
        "musllinux_version": list(_manylinux.get_musllinux_version()) if hasattr(_manylinux, "get_musllinux_version") else None,
    }
except Exception:
    manylinux = None
try:
    cs_gnu = os.confstr("CS_GNU_LIBC_VERSION")
except Exception:
    cs_gnu = None
paths = sysconfig.get_paths()
out = {
    "sys_executable": sys.executable,
    "sys_prefix": sys.prefix,
    "sys_base_prefix": getattr(sys, "base_prefix", sys.prefix),
    "stdlib": paths.get("stdlib", ""),
    "purelib": paths.get("purelib", ""),
    "platlib": paths.get("platlib", ""),
    "scripts": paths.get("scripts", ""),
    "data": paths.get("data", ""),
    "include": paths.get("include", ""),
    "os_name": os.name,
    "sys_platform": sys.platform,
    "platform_machine": platform.machine(),
    "platform_system": platform.system(),
    "platform_release": platform.release(),
    "platform_version": platform.version(),
    "platform_python_implementation": platform.python_implementation(),
    "python_full_version": platform.python_version(),
    "implementation_name": sys.implementation.name,
    "implementation_version": (
        "{0}.{1}.{2}".format(*sys.implementation.version[:3])
        if hasattr(sys.implementation, "version")
        else platform.python_version()
    ),
    "major": sys.version_info.major,
    "minor": sys.version_info.minor,
    "micro": sys.version_info.micro,
    "releaselevel": sys.version_info.releaselevel,
    "serial": sys.version_info.serial,
    "abiflags": getattr(sys, "abiflags", ""),
    "soabi": sysconfig.get_config_var("SOABI") or "",
    "sysconfig_platform": sysconfig.get_platform(),
    "pointer_size": 8 if sys.maxsize > 2**32 else 4,
    "manylinux": manylinux,
    "cs_gnu_libc": cs_gnu,
}
print(json.dumps(out))
)PY";

// Собрать список имён исполняемых файлов для поиска в системе
std::vector<std::string> default_search_names() {
#if defined(_WIN32)
    return {
        "python3.exe", "python.exe", "python", "python3",
        "py.exe", "pypy3.exe", "graalpy.exe",
    };
#else
    return {
        "python3", "python",
        "python3.13", "python3.12", "python3.11", "python3.10",
        "python3.9", "python3.8", "python3.14",
        "python3.13t", "python3.14t",
        "pypy3", "graalpy",
    };
#endif
}

// Стандартные Unix-директории для поиска интерпретаторов
std::vector<std::filesystem::path> standard_unix_dirs() {
    std::vector<std::filesystem::path> dirs;
#if defined(_WIN32)
    return dirs;
#else
    dirs.push_back("/usr/bin");
    dirs.push_back("/usr/local/bin");
    dirs.push_back("/opt/homebrew/bin");
    dirs.push_back("/bin");
    // Также проверить пользовательские каталоги ~/.local/bin и ~/.cargo/bin
    if (const char* home = std::getenv("HOME"); home && *home) {
        dirs.emplace_back(std::filesystem::path(home) / ".local" / "bin");
    }
    return dirs;
#endif
}

// Разбить PATH по разделителю
std::vector<std::filesystem::path> path_dirs_from_env() {
    std::vector<std::filesystem::path> dirs;
    const char* path_env = std::getenv("PATH");
    if (!path_env || !*path_env) return dirs;
    std::string_view raw(path_env);
#if defined(_WIN32)
    constexpr char sep = ';';
#else
    constexpr char sep = ':';
#endif
    std::size_t start = 0;
    while (start <= raw.size()) {
        std::size_t pos = raw.find(sep, start);
        if (pos == std::string_view::npos) {
            if (start < raw.size()) dirs.emplace_back(std::string(raw.substr(start)));
            break;
        }
        if (pos > start) dirs.emplace_back(std::string(raw.substr(start, pos - start)));
        start = pos + 1;
    }
    return dirs;
}

} // namespace

std::variant<Interpreter, InterpreterError> Interpreter::query(
    const std::filesystem::path& executable,
    PythonSource source) {
    std::error_code ec;
    if (!std::filesystem::exists(executable, ec) || ec) {
        return InterpreterError::not_found(
            "Python executable not found: " + executable.string(), executable);
    }

    // Запуск через yv::unix_util::run_subprocess (POSIX fork/execvp, без shell)
    // Если передан симлинк, запуск идёт по указанному пути (важно для виртуальных окружений)
    std::vector<std::string> argv;
    argv.push_back(executable.string());
    argv.push_back("-I"); // изолированный режим, без user site
    argv.push_back("-c");
    argv.push_back(kIntrospectScript);

    yv::unix_util::SubprocessOptions opts;
    opts.capture_stdout = true;
    opts.capture_stderr = true;
    // Если прямой путь не запустился (например, относительный файл без '/'), пробуем через PATH
    auto res = yv::unix_util::run_subprocess(argv, opts);

    if (res.exit_code != 0) {
        // Повторная попытка без -I для старых/нестандартных интерпретаторов
        argv.erase(argv.begin() + 1);
        res = yv::unix_util::run_subprocess(argv, opts);
    }

    if (res.exit_code != 0 || res.stdout_str.empty()) {
        return InterpreterError::query_failed(
            executable,
            "Failed to query Python interpreter at `" + executable.string() + "` (exit " +
                std::to_string(res.exit_code) + "): " + res.stderr_str);
    }

    // Выделить последнюю непустую строку, содержащую JSON
    std::string trimmed = res.stdout_str;
    while (!trimmed.empty() && (trimmed.back() == '\n' || trimmed.back() == '\r' || trimmed.back() == ' ')) {
        trimmed.pop_back();
    }
    auto last_nl = trimmed.rfind('\n');
    std::string json_line = (last_nl == std::string::npos) ? trimmed : trimmed.substr(last_nl + 1);

    auto built = interpreter_from_json(executable, source, json_line);
    if (std::holds_alternative<InterpreterError>(built)) {
        return built;
    }

    Interpreter interp = std::move(std::get<Interpreter>(built));

    // Убедиться, что sys_executable указывает на переданный путь (для venv сохраняем symlink путь)
    // Python в venv возвращает sys.executable = <venv>/bin/python, что корректно.
    if (interp.sys_executable.empty()) {
        interp.sys_executable = canonicalize_executable(executable);
    }
    return interp;
}

std::optional<Interpreter> Interpreter::find_interpreter(
    std::string_view query_str,
    PythonSource source) {
    if (query_str.empty()) return std::nullopt;

    std::filesystem::path q(query_str);

    // 1. Явный путь (содержит '/' или существует как файл)
    if (query_str.find('/') != std::string_view::npos ||
        query_str.find('\\') != std::string_view::npos) {
        auto res = Interpreter::query(q, source);
        if (auto* interp = std::get_if<Interpreter>(&res)) {
            return *interp;
        }
        return std::nullopt;
    }

    // 2. Относительный файл в текущей директории
    std::error_code ec;
    if (std::filesystem::is_regular_file(q, ec) && !ec) {
        auto res = Interpreter::query(q, source);
        if (auto* interp = std::get_if<Interpreter>(&res)) {
            return *interp;
        }
    }

    // 3. Поиск по PATH
    if (auto found = find_executable_in_path(query_str)) {
        auto res = Interpreter::query(*found, source);
        if (auto* interp = std::get_if<Interpreter>(&res)) {
            return *interp;
        }
    }

    return std::nullopt;
}

std::optional<Interpreter> Interpreter::find_default_python() {
    // 1. Активное виртуальное окружение VIRTUAL_ENV
    if (const char* venv = std::getenv("VIRTUAL_ENV"); venv && *venv) {
        std::filesystem::path venv_path(venv);
#if defined(_WIN32)
        std::filesystem::path py = venv_path / "Scripts" / "python.exe";
#else
        std::filesystem::path py = venv_path / "bin" / "python";
        std::error_code ec;
        if (!std::filesystem::exists(py, ec) || ec) {
            py = venv_path / "bin" / "python3";
        }
#endif
        if (auto interp = Interpreter::find_interpreter(py.string(), PythonSource::ActiveEnvironment)) {
            return interp;
        }
    }

    // 2. Поиск в PATH: python3, python, затем версионные имена
    const std::vector<std::string> primary_names = {
#if defined(_WIN32)
        "python3.exe", "python.exe", "python", "python3"
#else
        "python3", "python"
#endif
    };
    for (const auto& name : primary_names) {
        if (auto interp = Interpreter::find_interpreter(name, PythonSource::SearchPath)) {
            return interp;
        }
    }

    // 3. Версионные имена в PATH
    for (const auto& name : default_search_names()) {
        if (auto interp = Interpreter::find_interpreter(name, PythonSource::SearchPath)) {
            return interp;
        }
    }

    // 4. Стандартные системные каталоги
    for (const auto& dir : standard_unix_dirs()) {
        for (const auto& name : primary_names) {
            if (auto exe = find_executable_in_dir(dir, name)) {
                auto res = Interpreter::query(*exe, PythonSource::SearchPath);
                if (auto* interp = std::get_if<Interpreter>(&res)) {
                    return *interp;
                }
            }
        }
    }

    return std::nullopt;
}

std::vector<Interpreter> Interpreter::find_all_interpreters() {
    std::vector<Interpreter> results;
    // Отслеживаем уже опрошенные канонические пути, чтобы не дублировать симлинки
    std::set<std::string> seen_canonical;

    auto try_candidate = [&](const std::filesystem::path& exe, PythonSource src) {
        if (exe.empty()) return;
        std::error_code ec;
        if (!std::filesystem::exists(exe, ec) || ec) return;
        auto canon = canonicalize_executable(exe).string();
        if (seen_canonical.contains(canon)) return;
        seen_canonical.insert(canon);

        auto res = Interpreter::query(exe, src);
        if (auto* interp = std::get_if<Interpreter>(&res)) {
            results.push_back(std::move(*interp));
        }
    };

    // 1. Каталоги из PATH
    auto path_dirs = path_dirs_from_env();
    const auto search_names = default_search_names();
    for (const auto& dir : path_dirs) {
        for (const auto& name : search_names) {
            if (auto exe = find_executable_in_dir(dir, name)) {
                try_candidate(*exe, PythonSource::SearchPath);
            }
        }
    }

    // 2. Стандартные системные каталоги
    for (const auto& dir : standard_unix_dirs()) {
        for (const auto& name : search_names) {
            if (auto exe = find_executable_in_dir(dir, name)) {
                try_candidate(*exe, PythonSource::SearchPath);
            }
        }
    }

    return results;
}

} // namespace yv::python
