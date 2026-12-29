// yv-python-interpreter: построение Interpreter, маркеров PEP 508 и поиск путей
// Паритет с upstream crates/uv-python-interpreter/src/interpreter.rs

#include "yv/python_interpreter.hpp"

#include "yv/pep440.hpp"
#include "yv/platform.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace yv::python {

namespace {

// Получить переменную окружения безопасно (nullptr -> пустая строка)
std::string env_or_empty(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

// Разделить строку PATH по ':'
std::vector<std::string> split_path_list(std::string_view raw) {
    std::vector<std::string> out;
#if defined(_WIN32)
    constexpr char sep = ';';
#else
    constexpr char sep = ':';
#endif
    std::size_t start = 0;
    while (start <= raw.size()) {
        std::size_t pos = raw.find(sep, start);
        if (pos == std::string_view::npos) {
            if (start < raw.size()) {
                out.emplace_back(raw.substr(start));
            }
            break;
        }
        if (pos > start) {
            out.emplace_back(raw.substr(start, pos - start));
        }
        start = pos + 1;
    }
    return out;
}

// Проверить, исполняемый ли файл по POSIX-правам
bool is_executable_file(const std::filesystem::path& p) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec) || ec) {
        return false;
    }
#if !defined(_WIN32)
    auto st = std::filesystem::status(p, ec);
    if (ec) return false;
    auto perms = st.permissions();
    return (perms & std::filesystem::perms::owner_exec) != std::filesystem::perms::none ||
           (perms & std::filesystem::perms::group_exec) != std::filesystem::perms::none ||
           (perms & std::filesystem::perms::others_exec) != std::filesystem::perms::none;
#else
    return true;
#endif
}

// Взять строку из JSON-объекта с дефолтом
std::string jstr(const nlohmann::json& obj, const char* key, std::string def = {}) {
    if (!obj.contains(key) || obj[key].is_null()) return def;
    if (obj[key].is_string()) return obj[key].get<std::string>();
    return obj[key].dump();
}

int jint(const nlohmann::json& obj, const char* key, int def = 0) {
    if (!obj.contains(key) || obj[key].is_null()) return def;
    if (obj[key].is_number_integer()) return obj[key].get<int>();
    if (obj[key].is_string()) {
        try { return std::stoi(obj[key].get<std::string>()); } catch (...) { return def; }
    }
    return def;
}

// Нормализовать prerelease строку из (releaselevel, serial) в PEP 440 ("a1", "b2", "rc1")
std::optional<yv::Prerelease> parse_prerelease(const std::string& level, int serial) {
    if (level.empty() || level == "final") return std::nullopt;
    std::string prefix;
    if (level == "alpha" || level == "a") prefix = "a";
    else if (level == "beta" || level == "b") prefix = "b";
    else if (level == "candidate" || level == "c" || level == "rc") prefix = "rc";
    else return std::nullopt;
    std::string full = prefix + std::to_string(serial);
    auto parsed = yv::Prerelease::parse(full);
    if (auto* p = std::get_if<yv::Prerelease>(&parsed)) return *p;
    return std::nullopt;
}

// Отобразить sys.implementation.name -> каноническое implementation_name
std::string normalize_impl_name(std::string_view raw) {
    std::string lower;
    lower.reserve(raw.size());
    for (char c : raw) {
        lower.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c));
    }
    if (lower.empty()) return "cpython";
    return lower;
}

// Построить ABI-тег по реализации, версии и признакам (freethreaded/debug)
std::string compute_abi_tag(std::string_view impl, uint8_t major, uint8_t minor,
                            bool gil_disabled, bool debug_enabled,
                            const std::string& soabi) {
    if (!soabi.empty()) {
        // upstream uv использует SOABI напрямую, если он задан и не пуст
        return soabi;
    }
    if (impl == "cpython") {
        std::string abi = "cp" + std::to_string(major) + std::to_string(minor);
        if (debug_enabled) abi.push_back('d');
        if (gil_disabled) abi.push_back('t');
        return abi;
    }
    if (impl == "pypy") {
        return "pypy" + std::to_string(major) + std::to_string(minor);
    }
    if (impl == "graalpy") {
        return "graalpy_" + std::to_string(major) + std::to_string(minor) + "_native";
    }
    return "none";
}

// Построить платформенный тег из sys.platform и platform.machine / sysconfig.get_platform
std::string compute_platform_tag(const std::string& sys_platform,
                                 const std::string& machine,
                                 const std::string& sysconfig_platform) {
    if (!sysconfig_platform.empty()) {
        return sysconfig_platform;
    }
    std::string arch = machine;
    std::transform(arch.begin(), arch.end(), arch.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (sys_platform == "linux") return "linux_" + arch;
    if (sys_platform == "darwin") return "macosx_11_0_" + arch;
    if (sys_platform == "win32") return "win_" + arch;
    return sys_platform + "_" + arch;
}

} // namespace

std::filesystem::path canonicalize_executable(const std::filesystem::path& path) {
    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(path, ec);
    if (!ec && !canonical.empty()) {
        return canonical;
    }
    auto abs_p = std::filesystem::absolute(path, ec);
    if (!ec) return abs_p;
    return path;
}

std::string default_python_executable_name() {
#if defined(_WIN32)
    return "python.exe";
#else
    return "python";
#endif
}

std::optional<std::filesystem::path> find_executable_in_dir(
    const std::filesystem::path& dir,
    std::string_view name) {
    if (dir.empty() || name.empty()) return std::nullopt;
    std::filesystem::path candidate = dir / std::string(name);
    if (is_executable_file(candidate)) {
        return candidate;
    }
#if defined(_WIN32)
    if (candidate.extension() != ".exe") {
        auto with_exe = candidate;
        with_exe += ".exe";
        if (is_executable_file(with_exe)) return with_exe;
    }
#endif
    return std::nullopt;
}

std::optional<std::filesystem::path> find_executable_in_path(std::string_view name) {
    std::string path_env = env_or_empty("PATH");
    for (const auto& dir : split_path_list(path_env)) {
        if (auto found = find_executable_in_dir(dir, name)) {
            return found;
        }
    }
    return std::nullopt;
}

bool is_virtualenv_dir(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec) return false;
    return std::filesystem::is_regular_file(dir / "pyvenv.cfg", ec) && !ec;
}

std::optional<std::filesystem::path> find_virtualenv_root(const std::filesystem::path& executable) {
    std::error_code ec;
    auto abs_exe = std::filesystem::absolute(executable, ec);
    if (ec) return std::nullopt;
    auto dir = abs_exe.parent_path();
    // Для Unix: <venv>/bin/python -> parent = <venv>
    // Для Windows: <venv>/Scripts/python.exe -> parent = <venv>
    if (is_virtualenv_dir(dir.parent_path())) {
        return dir.parent_path();
    }
    // Разрешить симлинк на реальный файл, если каталог не содержит pyvenv.cfg
    auto canon = canonicalize_executable(abs_exe);
    if (is_virtualenv_dir(canon.parent_path().parent_path())) {
        return canon.parent_path().parent_path();
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> find_venv_site_packages(
    const std::filesystem::path& venv_dir,
    const PythonVersion& version) {
    std::error_code ec;
    std::string ver_tag = std::to_string(version.major()) + "." + std::to_string(version.minor());
    std::vector<std::filesystem::path> candidates;
#if defined(_WIN32)
    candidates.push_back(venv_dir / "Lib" / "site-packages");
#else
    candidates.push_back(venv_dir / "lib" / ("python" + ver_tag) / "site-packages");
    candidates.push_back(venv_dir / "lib64" / ("python" + ver_tag) / "site-packages");
    candidates.push_back(venv_dir / "lib" / "site-packages");
#endif
    for (const auto& c : candidates) {
        if (std::filesystem::is_directory(c, ec) && !ec) {
            return c;
        }
    }
    return std::nullopt;
}

yv::Version Interpreter::implementation_version_pep440() const {
    if (!implementation_version.empty()) {
        auto parsed = yv::Version::parse(implementation_version);
        if (auto* v = std::get_if<yv::Version>(&parsed)) {
            return *v;
        }
    }
    return version().python_full_version();
}

bool Interpreter::is_virtualenv() const {
    return sys_prefix != sys_base_prefix && !sys_base_prefix.empty();
}

MarkerEnvironment Interpreter::markers() const {
    MarkerEnvironment env;
    env.implementation_name = implementation_name.empty() ? "cpython" : implementation_name;
    env.implementation_version = implementation_version_pep440();
    env.os_name = os_name.empty() ? "posix" : os_name;
    env.platform_machine = platform_machine;
    env.platform_python_implementation = platform_python_implementation.empty()
        ? std::string(to_string(static_cast<ImplementationName>(
              implementation_name == "pypy" ? ImplementationName::PyPy
              : implementation_name == "graalpy" ? ImplementationName::GraalPy
              : implementation_name == "pyodide" ? ImplementationName::Pyodide
                                                 : ImplementationName::CPython)))
        : platform_python_implementation;
    env.platform_release = platform_release;
    env.platform_system = platform_system;
    env.platform_version = platform_version;

    // python_full_version и python_version
    if (!python_full_version.empty()) {
        auto parsed = yv::Version::parse(python_full_version);
        if (auto* v = std::get_if<yv::Version>(&parsed)) {
            env.python_full_version = *v;
        } else {
            env.python_full_version = version().python_full_version();
        }
    } else {
        env.python_full_version = version().python_full_version();
    }

    if (!python_version.empty()) {
        auto parsed = yv::Version::parse(python_version);
        if (auto* v = std::get_if<yv::Version>(&parsed)) {
            env.python_version = *v;
        } else {
            env.python_version = version().python_version();
        }
    } else {
        env.python_version = version().python_version();
    }

    env.sys_platform = sys_platform.empty() ? "linux" : sys_platform;
    return env;
}

yv::pypi::ResolverMarkerEnvironment Interpreter::resolver_markers() const {
    return resolver_marker_environment_from_interpreter(*this);
}

yv::pypi::ResolverMarkerEnvironment resolver_marker_environment_from_interpreter(
    const Interpreter& interp) {
    MarkerEnvironment env = interp.markers();
    return yv::pypi::ResolverMarkerEnvironment::from_marker_environment(env);
}

std::string Interpreter::to_string() const {
    std::ostringstream oss;
    oss << implementation_name << " " << python_full_version;
    if (!python_prerelease) {
        // уже содержит prerelease в python_full_version
    }
    oss << " (" << sys_executable.string() << ")";
    return oss.str();
}

std::variant<Interpreter, InterpreterError> interpreter_from_json(
    const std::filesystem::path& executable,
    PythonSource source,
    std::string_view json_text) {
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(json_text);
    } catch (const std::exception& e) {
        return InterpreterError::invalid_response(
            executable, std::string("Failed to parse interpreter JSON: ") + e.what());
    }

    if (!j.is_object()) {
        return InterpreterError::invalid_response(executable, "Interpreter JSON is not an object");
    }

    Interpreter interp;
    interp.source = source;
    interp.sys_executable = jstr(j, "sys_executable", canonicalize_executable(executable).string());
    if (interp.sys_executable.empty()) {
        interp.sys_executable = executable;
    }
    interp.sys_prefix = jstr(j, "sys_prefix");
    interp.sys_base_prefix = jstr(j, "sys_base_prefix", interp.sys_prefix.string());
    if (interp.sys_base_prefix.empty()) {
        interp.sys_base_prefix = interp.sys_prefix;
    }

    interp.python_major = static_cast<uint8_t>(jint(j, "major", 0));
    interp.python_minor = static_cast<uint8_t>(jint(j, "minor", 0));
    interp.python_patch = static_cast<uint8_t>(jint(j, "micro", 0));
    if (interp.python_major == 0) {
        return InterpreterError::invalid_response(executable, "Python major version is 0 or missing");
    }

    interp.python_prerelease = parse_prerelease(
        jstr(j, "releaselevel"), jint(j, "serial", 0));

    interp.implementation_name = normalize_impl_name(jstr(j, "implementation_name", "cpython"));
    interp.implementation_version = jstr(j, "implementation_version");
    if (interp.implementation_version.empty()) {
        interp.implementation_version =
            std::to_string(interp.python_major) + "." +
            std::to_string(interp.python_minor) + "." +
            std::to_string(interp.python_patch);
    }

    interp.os_name = jstr(j, "os_name", "posix");
    interp.sys_platform = jstr(j, "sys_platform", "linux");
    interp.platform_machine = jstr(j, "platform_machine");
    interp.platform_system = jstr(j, "platform_system");
    interp.platform_release = jstr(j, "platform_release");
    interp.platform_version = jstr(j, "platform_version");
    interp.platform_python_implementation = jstr(j, "platform_python_implementation");
    interp.python_full_version = jstr(j, "python_full_version");
    if (interp.python_full_version.empty()) {
        interp.python_full_version = interp.version().to_string();
    }
    interp.python_version = std::to_string(interp.python_major) + "." +
                            std::to_string(interp.python_minor);

    interp.pointer_size = static_cast<uint8_t>(jint(j, "pointer_size", 8));

    std::string abiflags = jstr(j, "abiflags");
    interp.gil_disabled = abiflags.find('t') != std::string::npos;
    interp.debug_enabled = abiflags.find('d') != std::string::npos;

    std::string soabi = jstr(j, "soabi");
    interp.abi_tag = compute_abi_tag(
        interp.implementation_name, interp.python_major, interp.python_minor,
        interp.gil_disabled, interp.debug_enabled, soabi);

    interp.platform_tag = compute_platform_tag(
        interp.sys_platform, interp.platform_machine, jstr(j, "sysconfig_platform"));

    std::string purelib = jstr(j, "purelib");
    std::string platlib = jstr(j, "platlib", purelib);
    std::string scripts = jstr(j, "scripts");
    std::string data = jstr(j, "data");
    std::string include_dir = jstr(j, "include");
    std::string stdlib_dir = jstr(j, "stdlib");

    interp.purelib = purelib;
    interp.platlib = platlib.empty() ? purelib : platlib;
    interp.scripts = scripts;
    interp.data = data;
    interp.include = include_dir;
    interp.stdlib = stdlib_dir;

    interp.scheme.purelib = interp.purelib;
    interp.scheme.platlib = interp.platlib;
    interp.scheme.scripts = interp.scripts;
    interp.scheme.data = interp.data;
    interp.scheme.include = interp.include;

    // Проверить наличие EXTERNALLY-MANAGED (PEP 668)
    if (!interp.stdlib.empty()) {
        auto ext_mgd = interp.stdlib / "EXTERNALLY-MANAGED";
        std::error_code ec;
        if (std::filesystem::is_regular_file(ext_mgd, ec) && !ec) {
            interp.externally_managed = ext_mgd;
        }
    }

    return interp;
}

} // namespace yv::python
