#pragma once
// yv-virtualenv: Pure C++ virtual environment creation
// Creates PEP 405 compliant virtual environments without
// calling python -m venv or any external process.
//
// Reference: https://peps.python.org/pep-0405/
// Reference: https://docs.python.org/3/library/venv.html

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace yv::virtualenv {

// ============================================================
// Platform detection
// ============================================================

enum class Platform { Linux, MacOS, Windows, Unknown };

Platform detect_platform() noexcept;
const char* platform_bin_dir(Platform p) noexcept;
const char* platform_lib_dir(Platform p) noexcept;
const char* platform_python_exe(Platform p) noexcept;

// ============================================================
// Python interpreter information
// ============================================================

struct PythonInfo {
    std::string executable;       // /usr/bin/python3
    std::string version;          // 3.11.6
    std::string version_major;    // 3
    std::string version_minor;    // 11
    std::string prefix;           // /usr
    std::string exec_prefix;      // /usr
    std::string libdir;           // /usr/lib/python3.11
    std::string site_packages;    // lib/python3.11/site-packages
    int version_major_int{0};
    int version_minor_int{0};
};

/// Discover Python interpreter and its configuration.
/// Tries: VIRTUAL_ENV, python3, python, then scans PATH.
PythonInfo discover_python(std::string_view explicit_path = {});

// ============================================================
// Venv creation options
// ============================================================

struct VenvOptions {
    std::filesystem::path path;       // target directory (default: .venv)
    std::string python;                // python executable to use
    bool with_pip{true};               // install pip after creation
    bool with_setuptools{false};       // install setuptools
    bool system_site_packages{false};  // allow access to system site-packages
    bool clear{false};                 // remove existing directory first
    bool symlinks{true};               // use symlinks instead of copies
    bool upgrade_deps{false};          // upgrade pip/setuptools
    std::string prompt;                // custom prompt string
};

// ============================================================
// Core API
// ============================================================

/// Create a virtual environment at the given path.
/// Returns true on success, false on failure with error written to stderr.
bool create(const std::filesystem::path& path,
            const std::string& python = "python3",
            bool seed = false,
            bool pip = true);

/// Create a virtual environment with full options.
/// Returns 0 on success, non-zero on failure.
int create_venv(const VenvOptions& opts);

/// Check if a directory is a valid virtual environment.
bool exists(const std::filesystem::path& path);

/// Get the path to the Python interpreter inside a venv.
std::optional<std::string> python_path(const std::filesystem::path& venv);

/// Get the Python version string from a venv.
/// Reads pyvenv.cfg or checks the interpreter symlink target.
std::optional<std::string> venv_version(const std::filesystem::path& venv);

// ============================================================
// Internal helpers (exposed for testing)
// ============================================================

/// Generate the content of pyvenv.cfg
std::string generate_pyvenv_cfg(const PythonInfo& info,
                                const VenvOptions& opts);

/// Generate the bash activate script
std::string generate_activate_script(const PythonInfo& info,
                                     const std::filesystem::path& venv_path,
                                     Platform plt);

/// Generate the fish activate script
std::string generate_activate_fish(const PythonInfo& info,
                                   const std::filesystem::path& venv_path,
                                   Platform plt);

/// Generate the csh activate script
std::string generate_activate_csh(const PythonInfo& info,
                                  const std::filesystem::path& venv_path,
                                  Platform plt);

/// Generate the PowerShell activate script
std::string generate_activate_ps1(const PythonInfo& info,
                                  const std::filesystem::path& venv_path,
                                  Platform plt);

} // namespace yv::virtualenv
