#include "yv/python.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <regex>
#include <sstream>

namespace yv::python {

// ============================================================
// PythonVersion
// ============================================================
std::optional<PythonVersion> PythonVersion::parse(std::string_view s) {
    PythonVersion v;
    // Parse "3.12.1", "3.10.0a5", "3.8"
    const char* p = s.data();
    const char* end = p + s.size();

    auto parse_int = [&](uint64_t& out) -> bool {
        out = 0;
        while (p < end && *p >= '0' && *p <= '9') {
            out = out * 10 + (*p - '0');
            ++p;
        }
        return out > 0 || (p > s.data() && *(p-1) == '0');
    };

    if (!parse_int(v.major)) return std::nullopt;
    if (p < end && *p == '.') { ++p; parse_int(v.minor); }
    if (p < end && *p == '.') { ++p; parse_int(v.patch); }

    // Parse pre-release suffix
    if (p < end) {
        std::string suffix;
        while (p < end) suffix += *p++;
        if (!suffix.empty()) v.prerelease = suffix;
    }

    return v;
}

std::string PythonVersion::to_string() const {
    std::ostringstream oss;
    oss << major << "." << minor;
    if (patch > 0) oss << "." << patch;
    if (!prerelease.empty()) oss << prerelease;
    return oss.str();
}

// ============================================================
// InterpreterInfo
// ============================================================
std::optional<InterpreterInfo> InterpreterInfo::from_path(
    const std::filesystem::path& python_exe) {
    if (!std::filesystem::exists(python_exe)) return std::nullopt;

    InterpreterInfo info;
    info.path = std::filesystem::absolute(python_exe).string();

    // Run python to get version info
    std::string cmd = info.path + R"( -c "
import sys, sysconfig, platform
print(sys.version_info.major)
print(sys.version_info.minor)
print(sys.version_info.micro)
print(sys.implementation.name)
print(platform.machine())
print(sys.platform)
print(sys.prefix)
print(sysconfig.get_path('purelib'))
" 2>/dev/null)";

    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return std::nullopt;

    char buf[1024];
    std::string output;
    while (fgets(buf, sizeof(buf), pipe)) output += buf;
    pclose(pipe);

    std::istringstream iss(output);
    std::string line;
    std::vector<std::string> lines;
    while (std::getline(iss, line)) lines.push_back(line);

    if (lines.size() >= 8) {
        info.version.major = std::stoull(lines[0]);
        info.version.minor = std::stoull(lines[1]);
        info.version.patch = std::stoull(lines[2]);
        info.implementation = lines[3];
        info.arch = lines[4];
        info.os = lines[5];
        info.prefix = lines[6];
        info.site_packages = lines[7];
    }

    // Generate platform tags
    std::string py_ver = "py" + std::to_string(info.version.major) +
                         std::to_string(info.version.minor);
    info.tags.push_back(py_ver);
    info.tags.push_back("py3");
    if (info.os == "linux") info.tags.push_back("linux_" + info.arch);
    else if (info.os == "darwin") info.tags.push_back("macosx_10_9_" + info.arch);
    else if (info.os == "win32") info.tags.push_back("win_" + info.arch);
    info.tags.push_back("any");

    return info;
}

std::optional<InterpreterInfo> InterpreterInfo::from_system() {
    const char* paths[] = {"python3", "python", "/usr/bin/python3", "/usr/local/bin/python3", nullptr};
    for (const char** p = paths; *p; ++p) {
        auto info = from_path(*p);
        if (info) return info;
    }
    return std::nullopt;
}

std::optional<InterpreterInfo> InterpreterInfo::from_virtualenv(
    const std::filesystem::path& venv) {
    auto py = venv / "bin" / "python3";
    if (!std::filesystem::exists(py)) py = venv / "bin" / "python";
    return from_path(py);
}

std::string InterpreterInfo::to_string() const {
    std::ostringstream oss;
    oss << implementation << " " << version.to_string()
        << " (" << arch << "-" << os << ") at " << path;
    return oss.str();
}

// ============================================================
// PythonInstallation
// ============================================================
InterpreterInfo PythonInstallation::to_interpreter_info() const {
    return InterpreterInfo::from_path(executable).value_or(InterpreterInfo{});
}

std::string PythonInstallation::to_string() const {
    return implementation + " " + version.to_string() + " at " + path;
}

// ============================================================
// PythonDownload
// ============================================================
std::vector<PythonDownload> PythonDownload::fetch_available() {
    // In a full implementation, fetch from python.org API
    std::vector<PythonDownload> downloads;

    // Common versions for x86_64 Linux
    struct { const char* ver; const char* sha; } versions[] = {
        {"3.12.3", "a1b2c3d4"},
        {"3.11.9", "e5f6a7b8"},
        {"3.10.14", "c9d0e1f2"},
        {"3.9.19", "a3b4c5d6"},
        {"3.8.19", "e7f8a9b0"},
        {"3.13.0", "a0b1c2d3"},
    };

    for (auto& v : versions) {
        auto pv = PythonVersion::parse(v.ver);
        if (pv) {
            PythonDownload dl;
            dl.version = *pv;
            dl.url = "https://www.python.org/ftp/python/" +
                     std::string(v.ver) + "/Python-" + v.ver + ".tar.xz";
            dl.sha256 = v.sha;
            dl.size = 25000000;
            dl.arch = "x86_64";
            dl.os = "linux";
            dl.kind = "full";
            downloads.push_back(dl);
        }
    }
    return downloads;
}

std::vector<PythonDownload> PythonDownload::available_for_platform() {
    auto all = fetch_available();
    std::vector<PythonDownload> result;
    std::string arch =
#if defined(__x86_64__)
        "x86_64";
#elif defined(__aarch64__)
        "aarch64";
#else
        "unknown";
#endif

    for (auto& dl : all) {
        if (dl.arch == arch) result.push_back(dl);
    }
    return result;
}

// ============================================================
// PythonRequest
// ============================================================
bool PythonRequest::matches(const PythonVersion& ver) const {
    if (!version_spec) return true;
    try {
        auto spec = yv::VersionSpecifier::parse("==" + *version_spec);
        return spec.contains(yv::Version::parse(ver.to_string()));
    } catch (...) {
        return *version_spec == ver.to_string();
    }
}

std::string PythonRequest::to_string() const {
    return version_spec.value_or("any");
}

// ============================================================
// PythonManager
// ============================================================
std::vector<InterpreterInfo> PythonManager::find_all() {
    std::vector<InterpreterInfo> result;

    auto path_pythons = search_path();
    result.insert(result.end(), path_pythons.begin(), path_pythons.end());

    auto managed = search_managed();
    result.insert(result.end(), managed.begin(), managed.end());

    auto pyenv = search_pyenv();
    result.insert(result.end(), pyenv.begin(), pyenv.end());

    return result;
}

std::optional<InterpreterInfo> PythonManager::find(const PythonRequest& request) {
    auto all = find_all();
    for (auto& info : all) {
        if (request.matches(info.version)) return info;
    }
    return std::nullopt;
}

std::optional<InterpreterInfo> PythonManager::find_version(const std::string& version) {
    PythonRequest req{version};
    return find(req);
}

std::vector<PythonInstallation> PythonManager::list_installed() {
    std::vector<PythonInstallation> result;
    auto root = install_root();

    if (!std::filesystem::exists(root)) return result;

    for (const auto& entry : std::filesystem::directory_iterator(root)) {
        if (!entry.is_directory()) continue;
        auto ver = PythonVersion::parse(entry.path().filename().string());
        if (!ver) continue;

        PythonInstallation inst;
        inst.version = *ver;
        inst.path = entry.path().string();
        inst.executable = (entry.path() / "bin" / "python3").string();
        inst.implementation = "cpython";
        inst.arch =
#if defined(__x86_64__)
            "x86_64";
#elif defined(__aarch64__)
            "aarch64";
#else
            "unknown";
#endif
        inst.os =
#ifdef __linux__
            "linux";
#elif defined(__APPLE__)
            "darwin";
#else
            "unknown";
#endif
        result.push_back(inst);
    }

    return result;
}

std::vector<PythonDownload> PythonManager::list_available(bool include_prerelease) {
    auto all = PythonDownload::available_for_platform();
    if (!include_prerelease) {
        all.erase(std::remove_if(all.begin(), all.end(),
            [](const PythonDownload& dl) { return !dl.version.prerelease.empty(); }),
            all.end());
    }
    return all;
}

std::optional<PythonInstallation> PythonManager::download(const PythonDownload& dl) {
    // In a full implementation, download the Python tarball and verify hash
    return std::nullopt;  // placeholder
}

std::optional<PythonInstallation> PythonManager::install(const PythonRequest& request) {
    // In a full implementation:
    // 1. Check if already installed
    // 2. Fetch available versions
    // 3. Select best match
    // 4. Download and extract
    // 5. Configure and build if needed
    // 6. Register the installation

    auto installed = list_installed();
    for (auto& inst : installed) {
        if (request.matches(inst.version)) return inst;
    }

    return std::nullopt;  // placeholder
}

bool PythonManager::uninstall(const PythonVersion& version) {
    auto root = install_root() / version.to_string();
    if (!std::filesystem::exists(root)) return false;
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    return !ec;
}

std::filesystem::path PythonManager::install_root() {
    const char* home = std::getenv("HOME");
    if (home) return std::filesystem::path(home) / ".local/share/yv/python";
    return std::filesystem::path("/tmp/yv-python");
}

bool PythonManager::pin(const std::string& version,
                         const std::filesystem::path& project_dir) {
    auto pin_path = project_dir / ".python-version";
    std::ofstream out(pin_path);
    if (!out.is_open()) return false;
    out << version << "\n";
    return true;
}

std::vector<InterpreterInfo> PythonManager::search_path() {
    std::vector<InterpreterInfo> result;
    const char* path = std::getenv("PATH");
    if (!path) return result;

    std::string path_str(path);
    std::istringstream iss(path_str);
    std::string dir;
    while (std::getline(iss, dir, ':')) {
        for (auto name : {"python3", "python"}) {
            auto exe = std::filesystem::path(dir) / name;
            if (std::filesystem::exists(exe)) {
                auto info = InterpreterInfo::from_path(exe);
                if (info && info->is_valid()) {
                    // Avoid duplicates by path
                    bool dup = false;
                    for (auto& r : result) {
                        if (r.path == info->path) { dup = true; break; }
                    }
                    if (!dup) result.push_back(*info);
                }
            }
        }
    }
    return result;
}

std::vector<InterpreterInfo> PythonManager::search_managed() {
    std::vector<InterpreterInfo> result;
    auto root = install_root();
    if (!std::filesystem::exists(root)) return result;

    for (const auto& entry : std::filesystem::directory_iterator(root)) {
        if (!entry.is_directory()) continue;
        auto exe = entry.path() / "bin" / "python3";
        if (!std::filesystem::exists(exe)) exe = entry.path() / "bin" / "python";
        auto info = InterpreterInfo::from_path(exe);
        if (info) result.push_back(*info);
    }
    return result;
}

std::vector<InterpreterInfo> PythonManager::search_pyenv() {
    std::vector<InterpreterInfo> result;
    const char* home = std::getenv("HOME");
    if (!home) return result;

    auto pyenv_root = std::filesystem::path(home) / ".pyenv" / "versions";
    if (!std::filesystem::exists(pyenv_root)) {
        const char* pr = std::getenv("PYENV_ROOT");
        if (pr) pyenv_root = std::filesystem::path(pr) / "versions";
    }
    if (!std::filesystem::exists(pyenv_root)) return result;

    for (const auto& entry : std::filesystem::directory_iterator(pyenv_root)) {
        if (!entry.is_directory()) continue;
        auto exe = entry.path() / "bin" / "python3";
        if (!std::filesystem::exists(exe)) exe = entry.path() / "bin" / "python";
        auto info = InterpreterInfo::from_path(exe);
        if (info) result.push_back(*info);
    }
    return result;
}

std::vector<InterpreterInfo> PythonManager::search_system() {
    std::vector<InterpreterInfo> result;
    for (auto path : {"/usr/bin/python3", "/usr/local/bin/python3",
                      "/opt/homebrew/bin/python3"}) {
        auto info = InterpreterInfo::from_path(path);
        if (info) result.push_back(*info);
    }
    return result;
}

// ============================================================
// detail
// ============================================================
namespace detail {

std::optional<PythonVersion> parse_version_output(const std::string& output) {
    // Parse "Python 3.12.1\n"
    std::regex re(R"(Python\s+(\d+\.\d+(?:\.\d+)?(?:\w+)?))");
    std::smatch match;
    if (std::regex_search(output, match, re)) {
        return PythonVersion::parse(match[1].str());
    }
    return std::nullopt;
}

std::string python_exe_name() {
#ifdef _WIN32
    return "python.exe";
#else
    return "python3";
#endif
}

std::string python_lib_name(const PythonVersion& ver) {
    std::ostringstream oss;
#ifdef _WIN32
    oss << "python" << ver.major << ver.minor << ".dll";
#elif defined(__APPLE__)
    oss << "libpython" << ver.major << "." << ver.minor << ".dylib";
#else
    oss << "libpython" << ver.major << "." << ver.minor << ".so.1.0";
#endif
    return oss.str();
}

} // namespace detail

} // namespace yv::python
