// yv-python: обратно совместимый фасад PythonManager поверх новых крейтов
// ZERO std::system / ZERO popen — всё делегируется в yv_python_interpreter/managed/discovery.

#include "yv/python.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace yv::python {

// ============================================================
// LegacyPythonVersion
// ============================================================

std::optional<LegacyPythonVersion> LegacyPythonVersion::parse(std::string_view s) {
    LegacyPythonVersion v;
    const char* p = s.data();
    const char* end = p + s.size();

    auto parse_int = [&](uint64_t& out) -> bool {
        out = 0;
        const char* start = p;
        while (p < end && *p >= '0' && *p <= '9') {
            out = out * 10 + static_cast<uint64_t>(*p - '0');
            ++p;
        }
        return p > start;
    };

    if (!parse_int(v.major)) return std::nullopt;
    if (p < end && *p == '.') { ++p; parse_int(v.minor); }
    if (p < end && *p == '.') { ++p; parse_int(v.patch); }

    if (p < end) {
        std::string suffix(p, end);
        if (!suffix.empty()) v.prerelease = suffix;
    }
    return v;
}

std::string LegacyPythonVersion::to_string() const {
    std::ostringstream oss;
    oss << major << "." << minor;
    if (patch > 0 || (major == 3 && minor >= 10)) {
        oss << "." << patch;
    }
    if (!prerelease.empty()) oss << prerelease;
    return oss.str();
}

// ============================================================
// BridgeInterpreter
// ============================================================

std::string BridgeInterpreter::version_string() const {
    std::ostringstream oss;
    oss << major << "." << minor << "." << patch << prerelease;
    return oss.str();
}

// ============================================================
// InterpreterInfo
// ============================================================

namespace {

InterpreterInfo info_from_bridge(const BridgeInterpreter& b) {
    InterpreterInfo info;
    info.path = b.path;
    info.version = LegacyPythonVersion{b.major, b.minor, b.patch, b.prerelease};
    info.implementation = b.implementation;
    info.arch = b.arch;
    info.os = b.os;
    info.prefix = b.prefix;
    info.site_packages = b.site_packages;

    std::string py_ver = "py" + std::to_string(b.major) + std::to_string(b.minor);
    info.tags.push_back(py_ver);
    info.tags.push_back("py" + std::to_string(b.major));
    if (b.os == "linux") info.tags.push_back("linux_" + b.arch);
    else if (b.os == "darwin") info.tags.push_back("macosx_11_0_" + b.arch);
    else if (b.os == "win32") info.tags.push_back("win_" + b.arch);
    info.tags.push_back("any");
    return info;
}

} // namespace

std::optional<InterpreterInfo> InterpreterInfo::from_path(
    const std::filesystem::path& python_exe) {
    auto b = bridge::query_interpreter(python_exe);
    if (!b) return std::nullopt;
    return info_from_bridge(*b);
}

std::optional<InterpreterInfo> InterpreterInfo::from_system() {
    auto b = bridge::find_default_interpreter();
    if (!b) return std::nullopt;
    return info_from_bridge(*b);
}

std::optional<InterpreterInfo> InterpreterInfo::from_virtualenv(
    const std::filesystem::path& venv) {
    auto exe = virtualenv_python_executable(venv);
    if (!exe) return std::nullopt;
    return from_path(*exe);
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
// PythonDownloadInfo
// ============================================================

std::vector<PythonDownloadInfo> PythonDownloadInfo::fetch_available() {
    std::vector<PythonDownloadInfo> downloads;
    struct Entry {
        const char* ver;
    };
    // Версии, доступные в python-build-standalone (uv 0.14.0)
    const Entry versions[] = {
        {"3.13.2"}, {"3.12.9"}, {"3.11.11"}, {"3.10.16"}, {"3.9.21"}, {"3.8.20"},
    };
    std::string arch =
#if defined(__x86_64__)
        "x86_64";
#elif defined(__aarch64__)
        "aarch64";
#else
        "unknown";
#endif
    std::string os =
#if defined(_WIN32)
        "win32";
#elif defined(__APPLE__)
        "darwin";
#else
        "linux";
#endif
    for (const auto& e : versions) {
        auto pv = LegacyPythonVersion::parse(e.ver);
        if (!pv) continue;
        PythonDownloadInfo dl;
        dl.version = *pv;
        dl.url = "https://github.com/astral-sh/python-build-standalone/releases/tag/" +
                 default_pbs_release_tag();
        dl.arch = arch;
        dl.os = os;
        dl.kind = "install_only";
        downloads.push_back(std::move(dl));
    }
    return downloads;
}

std::vector<PythonDownloadInfo> PythonDownloadInfo::available_for_platform() {
    return fetch_available();
}

// ============================================================
// LegacyPythonRequest
// ============================================================

bool LegacyPythonRequest::matches(const LegacyPythonVersion& ver) const {
    if (!version_spec || version_spec->empty()) return true;
    auto parsed = PythonRequest::parse(*version_spec);
    PythonVersion pv = PythonVersion::from_components(
        static_cast<uint8_t>(ver.major),
        static_cast<uint8_t>(ver.minor),
        static_cast<uint8_t>(ver.patch));
    if (parsed.kind() == PythonRequest::Kind::Version) {
        return parsed.version_request().matches_version(pv);
    }
    if (parsed.kind() == PythonRequest::Kind::ImplementationVersion) {
        return parsed.implementation_version().second.matches_version(pv);
    }
    return parsed.to_canonical_string() == ver.to_string();
}

std::string LegacyPythonRequest::to_string() const {
    return version_spec.value_or("any");
}

// ============================================================
// PythonManager
// ============================================================

std::vector<InterpreterInfo> PythonManager::find_all() {
    std::vector<InterpreterInfo> result;
    for (const auto& b : bridge::find_all_interpreters()) {
        result.push_back(info_from_bridge(b));
    }
    for (const auto& info : search_pyenv()) {
        bool dup = false;
        for (const auto& existing : result) {
            if (existing.path == info.path) { dup = true; break; }
        }
        if (!dup) result.push_back(info);
    }
    return result;
}

std::optional<InterpreterInfo> PythonManager::find(const LegacyPythonRequest& request) {
    auto all = find_all();
    for (const auto& info : all) {
        if (request.matches(info.version)) return info;
    }
    return std::nullopt;
}

std::optional<InterpreterInfo> PythonManager::find_version(const std::string& version) {
    LegacyPythonRequest req(version);
    return find(req);
}

std::vector<PythonInstallation> PythonManager::list_installed() {
    std::vector<PythonInstallation> result;
    ManagedPythonInstallations reg = ManagedPythonInstallations::from_settings_or_default();
    for (const auto& inst : reg.find_all()) {
        PythonInstallation item;
        const auto& pyv = inst.version();
        item.version.major = pyv.major();
        item.version.minor = pyv.minor();
        item.version.patch = pyv.patch().value_or(0);
        if (pyv.pre()) item.version.prerelease = pyv.pre()->to_string();
        item.path = inst.root().string();
        item.executable = inst.executable().string();
        item.implementation = inst.implementation();
        item.arch = inst.key().arch().to_string();
        item.os = inst.key().os().to_string();
        result.push_back(std::move(item));
    }
    return result;
}

std::vector<PythonDownloadInfo> PythonManager::list_available(bool include_prerelease) {
    auto all = PythonDownloadInfo::available_for_platform();
    if (!include_prerelease) {
        all.erase(std::remove_if(all.begin(), all.end(),
            [](const PythonDownloadInfo& dl) { return !dl.version.prerelease.empty(); }),
            all.end());
    }
    return all;
}

std::optional<PythonInstallation> PythonManager::install(const LegacyPythonRequest& request) {
    auto installed = list_installed();
    for (const auto& inst : installed) {
        if (request.matches(inst.version)) return inst;
    }

    auto req = PythonRequest::parse(request.to_string());
    auto dl_req = PythonDownloadRequest::from_request(req);
    if (!dl_req) return std::nullopt;
    auto dl_res = ManagedPythonDownload::from_request(*dl_req, PythonInstallMirror::from_env());
    if (!std::holds_alternative<ManagedPythonDownload>(dl_res)) return std::nullopt;

    auto inst_res = std::get<ManagedPythonDownload>(dl_res).download_and_install(install_root());
    if (!std::holds_alternative<ManagedPythonInstallation>(inst_res)) return std::nullopt;
    const auto& inst = std::get<ManagedPythonInstallation>(inst_res);

    PythonInstallation out;
    const auto& pyv = inst.version();
    out.version.major = pyv.major();
    out.version.minor = pyv.minor();
    out.version.patch = pyv.patch().value_or(0);
    out.path = inst.root().string();
    out.executable = inst.executable().string();
    out.implementation = inst.implementation();
    out.arch = inst.key().arch().to_string();
    out.os = inst.key().os().to_string();
    return out;
}

bool PythonManager::uninstall(const LegacyPythonVersion& version) {
    return bridge::remove_managed_installation(install_root().string(), version.to_string());
}

std::filesystem::path PythonManager::install_root() {
    return ManagedPythonInstallations::from_settings_or_default().root();
}

bool PythonManager::pin(const std::string& version,
                        const std::filesystem::path& project_dir) {
    auto pin_path = project_dir / ".python-version";
    std::error_code ec;
    if (project_dir != "." && project_dir != "") {
        std::filesystem::create_directories(project_dir, ec);
    }
    std::ofstream out(pin_path);
    if (!out.is_open()) return false;
    out << version << "\n";
    return true;
}

std::vector<InterpreterInfo> PythonManager::search_pyenv() {
    std::vector<InterpreterInfo> result;
    const char* home = std::getenv("HOME");
    if (!home) return result;

    auto pyenv_root = std::filesystem::path(home) / ".pyenv" / "versions";
    if (const char* pr = std::getenv("PYENV_ROOT"); pr && *pr) {
        pyenv_root = std::filesystem::path(pr) / "versions";
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(pyenv_root, ec) || ec) return result;

    for (const auto& entry : std::filesystem::directory_iterator(pyenv_root, ec)) {
        if (ec) break;
        if (!entry.is_directory(ec) || ec) continue;
        auto exe = entry.path() / "bin" / "python3";
        if (!std::filesystem::exists(exe, ec)) exe = entry.path() / "bin" / "python";
        if (std::filesystem::exists(exe, ec)) {
            if (auto info = InterpreterInfo::from_path(exe)) {
                result.push_back(std::move(*info));
            }
        }
    }
    return result;
}

// ============================================================
// detail
// ============================================================

namespace detail {

std::optional<LegacyPythonVersion> parse_version_output(const std::string& output) {
    std::regex re(R"(Python\s+(\d+\.\d+(?:\.\d+)?(?:\w+)?))");
    std::smatch match;
    if (std::regex_search(output, match, re)) {
        return LegacyPythonVersion::parse(match[1].str());
    }
    return std::nullopt;
}

std::string python_exe_name() {
#if defined(_WIN32)
    return "python.exe";
#else
    return "python3";
#endif
}

std::string python_lib_name(const LegacyPythonVersion& ver) {
    std::ostringstream oss;
#if defined(_WIN32)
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
