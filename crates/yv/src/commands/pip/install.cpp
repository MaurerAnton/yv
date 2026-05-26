#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/client.hpp"
#include "yv/install_wheel.hpp"
#include "yv/python.hpp"
#include "yv/virtualenv.hpp"

#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <chrono>

namespace yv {

// ================================================================
// Utility: PEP 503 name normalization
// ================================================================
namespace {

std::string normalize_pkg_name(std::string_view name) {
    std::string r;
    for (char c : name) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (c == '_' || c == '.') c = '-';
        r += c;
    }
    std::string result;
    bool last = false;
    for (char c : r) {
        if (c == '-') { if (!last) result += c; last = true; }
        else { result += c; last = false; }
    }
    return result;
}

// ================================================================
// Parsed requirement
// ================================================================
struct ParsedRequirement {
    std::string name;
    std::string version_spec;
    std::vector<std::string> extras;
    bool editable{false};
    std::string path_or_url;
};

ParsedRequirement parse_requirement(const std::string& raw) {
    ParsedRequirement req;
    std::string s = raw;

    if (s.starts_with("-e ") || s.starts_with("--editable ")) {
        req.editable = true;
        s = s.substr(s.find(' ') + 1);
        while (!s.empty() && s.front() == ' ') s.erase(0, 1);
    }

    if (s.starts_with("http") || s.starts_with("git+") ||
        s.starts_with("/") || s.starts_with(".")) {
        req.path_or_url = s;
        auto last_slash = s.rfind('/');
        if (last_slash != std::string::npos) {
            auto fname = s.substr(last_slash + 1);
            auto hash = fname.find('#');
            if (hash != std::string::npos) fname = fname.substr(0, hash);
            if (fname.ends_with(".git")) fname = fname.substr(0, fname.size() - 4);
            req.name = normalize_pkg_name(fname);
        }
        return req;
    }

    auto bracket = s.find('[');
    if (bracket != std::string::npos) {
        req.name = s.substr(0, bracket);
        auto close = s.find(']', bracket);
        if (close != std::string::npos) {
            auto extras_str = s.substr(bracket + 1, close - bracket - 1);
            std::istringstream iss(extras_str);
            std::string extra;
            while (std::getline(iss, extra, ',')) {
                while (!extra.empty() && extra.front() == ' ') extra.erase(0, 1);
                while (!extra.empty() && extra.back() == ' ') extra.pop_back();
                if (!extra.empty()) req.extras.push_back(extra);
            }
            s = s.substr(0, bracket) + s.substr(close + 1);
        }
    }

    auto op = s.find_first_of(">=<~!;\"");
    if (op != std::string::npos) {
        req.name = s.substr(0, op);
        auto semi = s.find(';', op);
        if (semi != std::string::npos) {
            req.version_spec = s.substr(op, semi - op);
        } else {
            req.version_spec = s.substr(op);
        }
    } else {
        req.name = s;
    }

    while (!req.name.empty() && req.name.back() == ' ') req.name.pop_back();
    req.name = normalize_pkg_name(req.name);
    return req;
}

// ================================================================
// Install plan entry
// ================================================================
struct InstallPlan {
    std::string name;
    std::string version;
    std::string wheel_path;
    bool already_installed{false};
    bool is_direct{false};
};

// ================================================================
// Real install pipeline using yv-client + yv-install-wheel
// ================================================================

/// Resolve latest version for a package via PyPI HTTP API
std::optional<std::string> resolve_latest_version(
    yv::client::PypiClient& pypi, const std::string& name) {
    auto versions = pypi.fetch_package_versions(name);
    if (versions.empty()) return std::nullopt;

    // Sort versions using PEP 440 ordering
    std::vector<yv::Version> parsed;
    for (const auto& v : versions) {
        try {
            parsed.push_back(yv::Version::parse(v));
        } catch (...) {}
    }
    if (parsed.empty()) return versions[0]; // fallback

    std::sort(parsed.begin(), parsed.end(), std::greater<yv::Version>{});
    return parsed[0].to_string();
}

/// Download a wheel for a package version using HTTP client
std::optional<std::string> download_wheel_http(
    yv::client::PypiClient& pypi,
    const std::string& name,
    const std::string& version,
    const std::string& cache_dir) {
    // Find best matching wheel
    auto best = pypi.find_best_wheel(name, version);
    if (!best) {
        // Try fetching version files and pick first available download
        auto files = pypi.fetch_version_files(name, version);
        if (files.empty()) return std::nullopt;
        best = files[0];
    }

    // Download it
    return pypi.download_dist(*best, cache_dir);
}

/// Check if a package is already installed (using Python importlib.metadata)
bool is_already_installed(const std::string& python,
                           const std::string& name) {
    std::string cmd = python + " -c \"import importlib.metadata; "
                      "print(importlib.metadata.version('" + name + "'))\" 2>/dev/null";
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return false;
    char buf[256] = {};
    fgets(buf, sizeof(buf), pipe);
    pclose(pipe);
    std::string installed(buf);
    while (!installed.empty() && (installed.back() == '\n' ||
           installed.back() == '\r')) installed.pop_back();
    return !installed.empty();
}

/// Discover target Python interpreter
std::string discover_target_python(bool use_system,
    const std::string& python_path, const std::string& target_dir) {
    if (!python_path.empty() && std::filesystem::exists(python_path))
        return python_path;
    if (!target_dir.empty()) {
        auto venv_py = std::filesystem::path(target_dir) / "bin" / "python3";
        if (std::filesystem::exists(venv_py)) return venv_py.string();
    }
    const char* venv = std::getenv("VIRTUAL_ENV");
    if (venv) {
        auto venv_py = std::filesystem::path(venv) / "bin" / "python3";
        if (std::filesystem::exists(venv_py)) return venv_py.string();
    }
    // Use PythonManager to find system python
    if (use_system) {
        auto sys = yv::python::InterpreterInfo::from_system();
        if (sys) return sys->path;
    }
    return "python3";
}

/// Progress bar rendering
void show_progress(size_t current, size_t total, const std::string& name) {
    int pct = total > 0 ? static_cast<int>(100.0 * current / total) : 100;
    std::cout << "\r  [" << std::string(pct / 5, '=')
              << std::string(20 - pct / 5, ' ')
              << "] " << pct << "% " << name << std::flush;
}

} // anonymous namespace

// ================================================================
// cmd_pip_install — REAL C++ implementation
// ================================================================
int cmd_pip_install(const std::vector<std::string>& args) {
    // --- Parse arguments ---
    std::vector<std::string> packages;
    std::string requirements_file;
    std::string python_path;
    std::string target_dir;
    std::string cache_dir;
    std::string index_url = "https://pypi.org/simple/";
    bool upgrade = false, reinstall = false, no_deps = false;
    bool dry_run = false, quiet = false, verbose = false;
    bool no_compile = false;

    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "-r" || args[i] == "--requirement") {
            if (i + 1 < args.size()) requirements_file = args[++i];
        } else if (args[i] == "--python" && i + 1 < args.size()) {
            python_path = args[++i];
        } else if (args[i] == "--target" || args[i] == "-t") {
            if (i + 1 < args.size()) target_dir = args[++i];
        } else if (args[i] == "--cache-dir" && i + 1 < args.size()) {
            cache_dir = args[++i];
        } else if (args[i] == "--index-url" && i + 1 < args.size()) {
            index_url = args[++i];
        } else if (args[i] == "-U" || args[i] == "--upgrade") {
            upgrade = true;
        } else if (args[i] == "--no-deps") {
            no_deps = true;
        } else if (args[i] == "--reinstall" || args[i] == "--force-reinstall") {
            reinstall = true;
        } else if (args[i] == "--dry-run") {
            dry_run = true;
        } else if (args[i] == "-q" || args[i] == "--quiet") {
            quiet = true;
        } else if (args[i] == "-v" || args[i] == "--verbose") {
            verbose = true;
        } else if (args[i] == "--no-compile") {
            no_compile = true;
        } else if (!args[i].starts_with("-")) {
            packages.push_back(args[i]);
        }
    }

    if (packages.empty() && requirements_file.empty()) {
        std::cerr << "Error: no packages specified.\n";
        std::cerr << "Usage: yv pip install [OPTIONS] <PACKAGE>...\n";
        std::cerr << "       yv pip install -r <REQUIREMENTS_FILE>\n";
        return 1;
    }

    // --- Setup ---
    if (cache_dir.empty()) {
        const char* xdg = std::getenv("XDG_CACHE_HOME");
        const char* home = std::getenv("HOME");
        cache_dir = xdg ? std::string(xdg) + "/yv" :
                    home ? std::string(home) + "/.cache/yv" : "/tmp/yv-cache";
    }
    std::filesystem::create_directories(cache_dir);

    // --- Discover Python ---
    std::string python = discover_target_python(true, python_path, target_dir);
    if (verbose) std::cout << "Using Python: " << python << std::endl;

    // --- Initialize PyPI client ---
    yv::client::PypiClient pypi;

    // --- Collect requirements ---
    std::vector<ParsedRequirement> requirements;
    for (auto& pkg : packages) {
        auto req = parse_requirement(pkg);
        if (!req.name.empty()) requirements.push_back(req);
    }
    if (!requirements_file.empty()) {
        std::ifstream rf(requirements_file);
        if (rf.is_open()) {
            std::string line;
            while (std::getline(rf, line)) {
                while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
                    line.erase(0, 1);
                if (line.empty() || line[0] == '#') continue;
                auto req = parse_requirement(line);
                if (!req.name.empty()) requirements.push_back(req);
            }
        }
    }

    if (requirements.empty()) {
        std::cout << "No packages to install." << std::endl;
        return 0;
    }

    if (!quiet) {
        std::cout << "Resolving " << requirements.size() << " package(s)...\n";
        for (auto& req : requirements) {
            std::cout << "  " << req.name;
            if (!req.version_spec.empty()) std::cout << " " << req.version_spec;
            if (!req.extras.empty()) {
                std::cout << " [";
                for (size_t i = 0; i < req.extras.size(); ++i) {
                    if (i > 0) std::cout << ",";
                    std::cout << req.extras[i];
                }
                std::cout << "]";
            }
            std::cout << "\n";
        }
    }

    // --- Resolution phase (HTTP to PyPI) ---
    std::vector<InstallPlan> plans;
    int resolved = 0, failed = 0, skipped = 0;

    for (auto& req : requirements) {
        // Check if already installed
        if (!reinstall && !upgrade) {
            if (is_already_installed(python, req.name)) {
                if (verbose) std::cout << "  " << req.name << " already installed.\n";
                ++skipped;
                continue;
            }
        }

        // Resolve version via PyPI HTTP API
        std::optional<std::string> version;
        if (!req.version_spec.empty()) {
            // Specific version requested
            version = req.version_spec;
            // Strip operator prefix if present
            if (version->starts_with("==")) *version = version->substr(2);
            else if (version->starts_with(">=")) *version = version->substr(2);
            else if (version->starts_with("<=")) *version = version->substr(2);
            else if (version->starts_with("~=")) *version = version->substr(2);
        } else {
            // Resolve latest from PyPI
            version = resolve_latest_version(pypi, req.name);
        }

        if (!version) {
            if (!quiet) std::cout << "  " << req.name << " -> FAILED (not found)\n";
            ++failed;
            continue;
        }

        // Download wheel via HTTP
        auto wheel = download_wheel_http(pypi, req.name, *version, cache_dir);
        if (!wheel) {
            if (!quiet) std::cout << "  " << req.name << " " << *version
                                  << " -> FAILED (download)\n";
            ++failed;
            continue;
        }

        InstallPlan plan;
        plan.name = req.name;
        plan.version = *version;
        plan.wheel_path = *wheel;
        plan.is_direct = true;
        plans.push_back(plan);

        if (!quiet) std::cout << "  " << req.name << " " << *version
                              << " -> RESOLVED\n";
        ++resolved;
    }

    if (dry_run) {
        std::cout << "\nDry run — would install " << plans.size()
                  << " package(s).\n";
        return 0;
    }

    if (plans.empty()) {
        if (failed > 0) return 1;
        std::cout << "All packages already installed. ("
                  << skipped << " skipped)\n";
        return 0;
    }

    // --- Installation phase (real C++ wheel installer) ---
    if (!quiet) std::cout << "\nInstalling " << plans.size() << " package(s)...\n";

    // Determine target directory
    std::string site_packages;
    if (!target_dir.empty()) {
        site_packages = target_dir;
    } else {
        const char* venv = std::getenv("VIRTUAL_ENV");
        if (venv) {
            // Install into venv
            auto sys = yv::python::InterpreterInfo::from_virtualenv(venv);
            if (sys) site_packages = sys->site_packages;
        }
        if (site_packages.empty()) {
            auto sys = yv::python::InterpreterInfo::from_system();
            if (sys) site_packages = sys->site_packages;
        }
    }

    int installed = 0;
    yv::install::WheelInstaller installer;

    for (size_t i = 0; i < plans.size(); ++i) {
        auto& plan = plans[i];
        if (!quiet) show_progress(i + 1, plans.size(), plan.name);

        bool ok = installer.install(plan.wheel_path, site_packages,
                                     true, !no_compile);
        if (ok) {
            ++installed;
        } else {
            if (!quiet) std::cout << "\n  WARNING: " << plan.name
                                  << " install failed\n";
        }
    }

    // --- Summary ---
    if (!quiet) std::cout << "\n\n";
    std::cout << "Installed " << installed << " package(s)";
    if (failed > 0) std::cout << ", " << failed << " failed";
    if (skipped > 0) std::cout << ", " << skipped << " skipped";
    std::cout << std::endl;

    return failed > 0 ? 1 : 0;
}

} // namespace yv
