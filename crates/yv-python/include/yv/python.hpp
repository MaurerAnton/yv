#pragma once
// yv-python: Python interpreter discovery, management, and installation
// C++20 translation of uv-python from uv

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "yv/pep440.hpp"

namespace yv::python {

// ============================================================
// Python version
// ============================================================
struct PythonVersion {
    uint64_t major{0};
    uint64_t minor{0};
    uint64_t patch{0};
    std::string prerelease;   // e.g., "a5", "rc1"

    static std::optional<PythonVersion> parse(std::string_view s);
    std::string to_string() const;
    auto operator<=>(const PythonVersion&) const = default;
    bool operator==(const PythonVersion&) const = default;
};

// ============================================================
// Python interpreter info
// ============================================================
struct InterpreterInfo {
    std::string path;                // absolute path to python executable
    PythonVersion version;           // parsed version
    std::string implementation;      // "cpython", "pypy", etc.
    std::string arch;                // "x86_64", "aarch64"
    std::string os;                  // "linux", "darwin", "windows"
    std::string prefix;              // sys.prefix
    std::string site_packages;       // site-packages path
    std::vector<std::string> tags;   // platform compatibility tags

    static std::optional<InterpreterInfo> from_path(const std::filesystem::path& python_exe);
    static std::optional<InterpreterInfo> from_system();
    static std::optional<InterpreterInfo> from_virtualenv(const std::filesystem::path& venv);

    bool is_valid() const { return !path.empty() && major() > 0; }
    uint64_t major() const { return version.major; }
    uint64_t minor() const { return version.minor; }

    std::string to_string() const;
};

// ============================================================
// Python installation (managed by yv)
// ============================================================
struct PythonInstallation {
    PythonVersion version;
    std::string path;              // installation directory
    std::string executable;        // path to python binary
    std::string implementation;    // "cpython"
    std::string arch;
    std::string os;
    std::chrono::system_clock::time_point installed_at;
    bool is_default{false};

    InterpreterInfo to_interpreter_info() const;
    std::string to_string() const;
};

// ============================================================
// Python download (available versions from python.org)
// ============================================================
struct PythonDownload {
    PythonVersion version;
    std::string url;
    std::string sha256;
    uint64_t size{0};
    std::string arch;
    std::string os;
    std::string kind;  // "install_only", "full"

    static std::vector<PythonDownload> fetch_available();
    static std::vector<PythonDownload> available_for_platform();
};

// ============================================================
// Python request — what version the user wants
// ============================================================
struct PythonRequest {
    std::optional<std::string> version_spec;  // e.g., "3.12", ">=3.10"
    std::optional<std::string> implementation; // e.g., "cpython"
    bool prerelease{false};

    bool matches(const PythonVersion& ver) const;
    std::string to_string() const;
};

// ============================================================
// Python manager — discovery, download, install, manage
// ============================================================
class PythonManager {
public:
    PythonManager() = default;

    /// Find all Python interpreters on the system
    std::vector<InterpreterInfo> find_all();

    /// Find a Python interpreter matching a request
    std::optional<InterpreterInfo> find(const PythonRequest& request);

    /// Find a specific Python version (installed or available)
    std::optional<InterpreterInfo> find_version(const std::string& version);

    /// List installed Python versions (managed by yv)
    std::vector<PythonInstallation> list_installed();

    /// List available Python versions for download
    std::vector<PythonDownload> list_available(bool include_prerelease = false);

    /// Download a Python version
    std::optional<PythonInstallation> download(const PythonDownload& dl);

    /// Install a Python version (download + extract)
    std::optional<PythonInstallation> install(const PythonRequest& request);

    /// Uninstall a Python version
    bool uninstall(const PythonVersion& version);

    /// Get the installation directory for managed Pythons
    static std::filesystem::path install_root();

    /// Pin the current project to a Python version
    bool pin(const std::string& version, const std::filesystem::path& project_dir = ".");

private:
    std::vector<InterpreterInfo> search_path();
    std::vector<InterpreterInfo> search_managed();
    std::vector<InterpreterInfo> search_pyenv();
    std::vector<InterpreterInfo> search_system();

    std::filesystem::path install_dir_;
};

// ============================================================
// Helpers
// ============================================================
namespace detail {
    /// Parse Python version from `python3 --version` output
    std::optional<PythonVersion> parse_version_output(const std::string& output);
    /// Get platform-specific executable name
    std::string python_exe_name();
    /// Get platform-specific shared library name
    std::string python_lib_name(const PythonVersion& ver);
}

} // namespace yv::python
