#include "yv/virtualenv.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <regex>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace yv::virtualenv {

// ============================================================
// Platform detection
// ============================================================

Platform detect_platform() noexcept {
#ifdef __linux__
    return Platform::Linux;
#elif defined(__APPLE__)
    return Platform::MacOS;
#elif defined(_WIN32)
    return Platform::Windows;
#else
    return Platform::Unknown;
#endif
}

const char* platform_bin_dir(Platform p) noexcept {
    switch (p) {
        case Platform::Windows: return "Scripts";
        default:                return "bin";
    }
}

const char* platform_lib_dir(Platform p) noexcept {
    return "lib";
}

const char* platform_python_exe(Platform p) noexcept {
    switch (p) {
        case Platform::Windows: return "python.exe";
        default:                return "python3";
    }
}

// ============================================================
// Helper: run a command and capture stdout
// ============================================================

namespace {

std::string run_and_capture(const std::string& cmd) {
    std::array<char, 256> buffer;
    std::string result;
    std::unique_ptr<FILE, int(*)(FILE*)> pipe(
        popen(cmd.c_str(), "r"), pclose);
    if (!pipe) return {};
    while (fgets(buffer.data(), buffer.size(), pipe.get()) != nullptr) {
        result += buffer.data();
    }
    // Trim trailing newline
    while (!result.empty() && (result.back() == '\n' || result.back() == '\r'))
        result.pop_back();
    return result;
}

bool file_exists(const std::filesystem::path& p) {
    std::error_code ec;
    return std::filesystem::exists(p, ec);
}

bool is_executable(const std::filesystem::path& p) {
    return access(p.c_str(), X_OK) == 0;
}

void write_text_file(const std::filesystem::path& p, const std::string& content) {
    std::ofstream f(p);
    if (!f) throw std::runtime_error("Cannot write to " + p.string());
    f << content;
    // Ensure trailing newline
    if (!content.empty() && content.back() != '\n') f << '\n';
}

void make_executable(const std::filesystem::path& p) {
    chmod(p.c_str(), 0755);
}

} // anonymous namespace

// ============================================================
// Python discovery
// ============================================================

PythonInfo discover_python(std::string_view explicit_path) {
    PythonInfo info;

    // Determine which Python to query
    std::string py;
    if (!explicit_path.empty()) {
        py = explicit_path;
    } else {
        // Check VIRTUAL_ENV first
        const char* venv = std::getenv("VIRTUAL_ENV");
        if (venv) {
            std::filesystem::path venv_bin = std::filesystem::path(venv) / "bin" / "python3";
            if (file_exists(venv_bin) && is_executable(venv_bin)) {
                py = venv_bin.string();
            }
        }
        // Try python3, then python
        if (py.empty()) {
            py = run_and_capture("command -v python3 2>/dev/null || command -v python 2>/dev/null");
            if (py.empty()) py = "python3"; // fallback
        }
    }

    // Check that python exists
    std::filesystem::path py_path(py);
    if (py_path.is_relative()) {
        // Resolve from PATH
        std::string resolved = run_and_capture("command -v " + py + " 2>/dev/null");
        if (!resolved.empty()) py = resolved;
    }

    if (!file_exists(py) || !is_executable(py)) {
        throw std::runtime_error("Python interpreter not found: " + py);
    }

    info.executable = std::filesystem::canonical(py).string();

    // Query Python for its configuration using sysconfig
    // We run one Python command to get all needed values as JSON-like output
    std::string query_cmd =
        "\"" + info.executable + "\" -c \""
        "import sys, sysconfig; "
        "print(sys.version.split()[0]); "        // line 1: version
        "print(str(sys.version_info.major)); "    // line 2: major
        "print(str(sys.version_info.minor)); "    // line 3: minor
        "print(sys.prefix); "                     // line 4: prefix
        "print(sys.exec_prefix); "                // line 5: exec_prefix
        "print(sysconfig.get_config_var('LIBDIR') or ''); \""  // line 6: libdir
        " 2>/dev/null";

    std::string output = run_and_capture(query_cmd);

    // Parse multi-line output
    std::istringstream iss(output);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r')) line.pop_back();
        lines.push_back(line);
    }

    if (lines.size() >= 6) {
        info.version = lines[0];
        info.version_major = lines[1];
        info.version_minor = lines[2];
        info.version_major_int = std::stoi(lines[1]);
        info.version_minor_int = std::stoi(lines[2]);
        info.prefix = lines[3];
        info.exec_prefix = lines[4];
        info.libdir = lines[5];
    } else {
        // Fallback: try simpler query
        std::string simple = run_and_capture(
            "\"" + info.executable + "\" -c \""
            "import sys; "
            "print(sys.version.split()[0]); "
            "print(sys.version_info.major); "
            "print(sys.version_info.minor); "
            "print(sys.prefix); "
            "print(sys.prefix); "
            "print('');\" 2>/dev/null");
        std::istringstream iss2(simple);
        lines.clear();
        while (std::getline(iss2, line)) {
            while (!line.empty() && (line.back() == '\r')) line.pop_back();
            lines.push_back(line);
        }
        if (lines.size() >= 5) {
            info.version = lines[0];
            info.version_major = lines[1];
            info.version_minor = lines[2];
            info.version_major_int = std::stoi(lines[1]);
            info.version_minor_int = std::stoi(lines[2]);
            info.prefix = lines[3];
            info.exec_prefix = lines[4];
        }
    }

    // Build library path
    std::string py_ver_short = info.version_major + "." + info.version_minor;
    if (info.libdir.empty() || info.libdir == "None" || info.libdir == "NULL") {
        // Standard locations
        info.libdir = info.prefix + "/lib/python" + py_ver_short;
    }

    info.site_packages = "lib/python" + py_ver_short + "/site-packages";

    return info;
}

// ============================================================
// pyvenv.cfg generation
// ============================================================

std::string generate_pyvenv_cfg(const PythonInfo& info, const VenvOptions& opts) {
    std::ostringstream cfg;
    cfg << "home = " << info.prefix << "\n";
    cfg << "include-system-site-packages = "
        << (opts.system_site_packages ? "true" : "false") << "\n";
    cfg << "version = " << info.version << "\n";

    if (!opts.prompt.empty()) {
        cfg << "prompt = " << opts.prompt << "\n";
    } else {
        // Default prompt is the directory name
        std::string dirname = opts.path.filename().string();
        if (dirname == "." || dirname.empty()) {
            dirname = std::filesystem::current_path().filename().string();
        }
        cfg << "prompt = " << dirname << "\n";
    }

    cfg << "executable = " << info.executable << "\n";
    cfg << "command = " << info.executable
        << " -m venv " << opts.path.string() << "\n";

    return cfg.str();
}

// ============================================================
// Activate script generation
// ============================================================

std::string generate_activate_script(const PythonInfo&,
                                     const std::filesystem::path& venv_path,
                                     Platform) {
    std::ostringstream s;
    std::string venv_abs = std::filesystem::absolute(venv_path).string();

    s << "# This file must be used with \"source bin/activate\" *from bash*\n";
    s << "# You cannot run it directly\n\n";
    s << "deactivate () {\n";
    s << "    unset -f pydoc >/dev/null 2>&1 || true\n\n";
    s << "    # reset old environment variables\n";
    s << "    # ! [ -z \"${VAR+_}\" ] : https://stackoverflow.com/a/13864829\n";
    s << "    if ! [ -z \"${_OLD_VIRTUAL_PATH:+_}\" ] ; then\n";
    s << "        PATH=\"$_OLD_VIRTUAL_PATH\"\n";
    s << "        export PATH\n";
    s << "        unset _OLD_VIRTUAL_PATH\n";
    s << "    fi\n";
    s << "    if ! [ -z \"${_OLD_VIRTUAL_PYTHONHOME:+_}\" ] ; then\n";
    s << "        PYTHONHOME=\"$_OLD_VIRTUAL_PYTHONHOME\"\n";
    s << "        export PYTHONHOME\n";
    s << "        unset _OLD_VIRTUAL_PYTHONHOME\n";
    s << "    fi\n\n";
    s << "    # This should detect bash and zsh, which have a hash command\n";
    s << "    # that must be called to get it to forget past commands.\n";
    s << "    if [ -n \"${BASH-}\" ] || [ -n \"${ZSH_VERSION-}\" ] ; then\n";
    s << "        hash -r 2>/dev/null\n";
    s << "    fi\n\n";
    s << "    if ! [ -z \"${_OLD_VIRTUAL_PS1:+_}\" ] ; then\n";
    s << "        PS1=\"$_OLD_VIRTUAL_PS1\"\n";
    s << "        export PS1\n";
    s << "        unset _OLD_VIRTUAL_PS1\n";
    s << "    fi\n\n";
    s << "    unset VIRTUAL_ENV\n";
    s << "    unset VIRTUAL_ENV_PROMPT\n";
    s << "    if [ ! \"${1-}\" = \"nondestructive\" ] ; then\n";
    s << "        # Self destruct!\n";
    s << "        unset -f deactivate\n";
    s << "    fi\n";
    s << "}\n\n";
    s << "# unset irrelevant variables\n";
    s << "deactivate nondestructive\n\n";
    s << "VIRTUAL_ENV=\"" << venv_abs << "\"\n";
    s << "export VIRTUAL_ENV\n\n";
    s << "_OLD_VIRTUAL_PATH=\"$PATH\"\n";
    s << "PATH=\"$VIRTUAL_ENV/" << platform_bin_dir(Platform::Linux) << ":$PATH\"\n";
    s << "export PATH\n\n";
    s << "if ! [ -z \"${PYTHONHOME-}\" ] ; then\n";
    s << "    _OLD_VIRTUAL_PYTHONHOME=\"$PYTHONHOME\"\n";
    s << "    unset PYTHONHOME\n";
    s << "fi\n\n";
    s << "if [ -z \"${VIRTUAL_ENV_DISABLE_PROMPT-}\" ] ; then\n";
    s << "    _OLD_VIRTUAL_PS1=\"${PS1-}\"\n";
    s << "    PS1=\"($(basename \"$VIRTUAL_ENV\")) ${PS1-}\"\n";
    s << "    export PS1\n";
    s << "fi\n\n";
    s << "# This should detect bash and zsh, which have a hash command\n";
    s << "# that must be called to get it to forget past commands.\n";
    s << "if [ -n \"${BASH-}\" ] || [ -n \"${ZSH_VERSION-}\" ] ; then\n";
    s << "    hash -r 2>/dev/null\n";
    s << "fi\n";

    return s.str();
}

std::string generate_activate_fish(const PythonInfo&,
                                   const std::filesystem::path& venv_path,
                                   Platform) {
    std::ostringstream s;
    std::string venv_abs = std::filesystem::absolute(venv_path).string();
    std::string bindir = std::filesystem::path(venv_abs) / "bin";

    s << "# This file must be used using `. " << bindir << "/activate.fish`\n";
    s << "# within fish.\n\n";
    s << "function deactivate --description 'Exit virtualenv mode and return to the normal environment.'\n\n";
    s << "    # reset old environment variables\n";
    s << "    if test -n \"$_OLD_VIRTUAL_PATH\"\n";
    s << "        set -gx PATH $_OLD_VIRTUAL_PATH\n";
    s << "        set -e _OLD_VIRTUAL_PATH\n";
    s << "    end\n\n";
    s << "    if test -n \"$_OLD_VIRTUAL_PYTHONHOME\"\n";
    s << "        set -gx PYTHONHOME $_OLD_VIRTUAL_PYTHONHOME\n";
    s << "        set -e _OLD_VIRTUAL_PYTHONHOME\n";
    s << "    end\n\n";
    s << "    if test -n \"$_OLD_FISH_PROMPT_OVERRIDE\"\n";
    s << "        functions -e fish_prompt\n";
    s << "        set -e _OLD_FISH_PROMPT_OVERRIDE\n";
    s << "        functions -c _old_fish_prompt fish_prompt\n";
    s << "        functions -e _old_fish_prompt\n";
    s << "    end\n\n";
    s << "    set -e VIRTUAL_ENV\n";
    s << "    set -e VIRTUAL_ENV_PROMPT\n";
    s << "    if test \"$argv[1]\" != \"nondestructive\"\n";
    s << "        # Self-destruct!\n";
    s << "        functions -e deactivate\n";
    s << "    end\n";
    s << "end\n\n";
    s << "# Unset irrelevant variables.\n";
    s << "deactivate nondestructive\n\n";
    s << "set -gx VIRTUAL_ENV \"" << venv_abs << "\"\n\n";
    s << "set -gx _OLD_VIRTUAL_PATH $PATH\n";
    s << "set -gx PATH \"$VIRTUAL_ENV/bin\" $PATH\n\n";
    s << "if test -z \"$VIRTUAL_ENV_DISABLE_PROMPT\"\n";
    s << "    # fish uses a function instead of an env var for the prompt.\n";
    s << "    if test -n \"$BASH_VERSION\"\n";
    s << "        #Override\n";
    s << "    else\n";
    s << "        if functions -q fish_prompt\n";
    s << "            functions -c fish_prompt _old_fish_prompt\n";
    s << "        end\n";
    s << "        function fish_prompt\n";
    s << "            printf '(%s) ' (basename \"$VIRTUAL_ENV\")\n";
    s << "            _old_fish_prompt\n";
    s << "        end\n";
    s << "    end\n";
    s << "    set -gx _OLD_FISH_PROMPT_OVERRIDE \"$VIRTUAL_ENV\"\n";
    s << "end\n";

    return s.str();
}

std::string generate_activate_csh(const PythonInfo&,
                                  const std::filesystem::path& venv_path,
                                  Platform) {
    std::ostringstream s;
    std::string venv_abs = std::filesystem::absolute(venv_path).string();

    s << "# This file must be used with \"source bin/activate.csh\" *from csh*.\n";
    s << "alias deactivate 'test $?_OLD_VIRTUAL_PATH != 0 && setenv PATH \"$_OLD_VIRTUAL_PATH\" && unset _OLD_VIRTUAL_PATH; rehash; test $?_OLD_VIRTUAL_PROMPT != 0 && set prompt=\"$_OLD_VIRTUAL_PROMPT\" && unset _OLD_VIRTUAL_PROMPT; unsetenv VIRTUAL_ENV; unsetenv VIRTUAL_ENV_PROMPT; test \"\\!:*\" != \"nondestructive\" && unalias deactivate'\n\n";
    s << "# Unset irrelevant variables.\n";
    s << "deactivate nondestructive\n\n";
    s << "setenv VIRTUAL_ENV \"" << venv_abs << "\"\n\n";
    s << "set _OLD_VIRTUAL_PATH=\"$PATH\"\n";
    s << "setenv PATH \"$VIRTUAL_ENV/bin:$PATH\"\n\n";
    s << "if (\"$?VIRTUAL_ENV_DISABLE_PROMPT\" == \"\") then\n";
    s << "    set prompt = '(`basename \"$VIRTUAL_ENV\"`) '\n";
    s << "endif\n";

    return s.str();
}

std::string generate_activate_ps1(const PythonInfo&,
                                  const std::filesystem::path& venv_path,
                                  Platform) {
    std::ostringstream s;
    std::string venv_abs = std::filesystem::absolute(venv_path).string();

    s << "$env:VIRTUAL_ENV=\"" << venv_abs << "\"\n\n";
    s << "if (! $env:VIRTUAL_ENV_DISABLE_PROMPT) {\n";
    s << "    $prompt = (Get-Item Env:VIRTUAL_ENV_PROMPT).Value\n";
    s << "    if ($prompt -eq $null) {\n";
    s << "        $prompt = (Split-Path -Path $env:VIRTUAL_ENV -Leaf)\n";
    s << "    }\n";
    s << "    Set-Item Env:_OLD_VIRTUAL_PROMPT -Value $env:PROMPT\n";
    s << "    Set-Item Env:PROMPT -Value \"($prompt) $env:PROMPT\"\n";
    s << "}\n\n";
    s << "function global:deactivate ([switch]$NonDestructive) {\n";
    s << "    if (Test-Path Env:_OLD_VIRTUAL_PATH) {\n";
    s << "        Set-Item Env:PATH -Value $env:_OLD_VIRTUAL_PATH\n";
    s << "        Remove-Item Env:_OLD_VIRTUAL_PATH\n";
    s << "    }\n";
    s << "    if (Test-Path Env:_OLD_VIRTUAL_PROMPT) {\n";
    s << "        Set-Item Env:PROMPT -Value $env:_OLD_VIRTUAL_PROMPT\n";
    s << "        Remove-Item Env:_OLD_VIRTUAL_PROMPT\n";
    s << "    }\n";
    s << "    if (Test-Path Env:_OLD_VIRTUAL_PYTHONHOME) {\n";
    s << "        Set-Item Env:PYTHONHOME -Value $env:_OLD_VIRTUAL_PYTHONHOME\n";
    s << "        Remove-Item Env:_OLD_VIRTUAL_PYTHONHOME\n";
    s << "    }\n";
    s << "    Remove-Item Env:VIRTUAL_ENV\n";
    s << "    if (! $NonDestructive) {\n";
    s << "        Remove-Item Function:deactivate\n";
    s << "    }\n";
    s << "}\n\n";

    return s.str();
}

// ============================================================
// Core venv creation
// ============================================================

bool create(const std::filesystem::path& path,
            const std::string& python,
            bool seed,
            bool pip) {
    VenvOptions opts;
    opts.path = path;
    opts.python = python;
    opts.with_pip = pip;
    opts.with_setuptools = seed;
    return create_venv(opts) == 0;
}

int create_venv(const VenvOptions& opts) {
    namespace fs = std::filesystem;
    std::error_code ec;

    auto plt = detect_platform();
    std::string bindir = platform_bin_dir(plt);
    std::string libdir_short = platform_lib_dir(plt);
    std::string py_exe = platform_python_exe(plt);

    // --- Step 1: Discover Python interpreter ---
    PythonInfo info;
    try {
        info = discover_python(opts.python);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << std::endl;
        return 1;
    }

    // --- Step 2: Prepare target directory ---
    fs::path target = opts.path;
    if (fs::exists(target, ec)) {
        if (opts.clear) {
            fs::remove_all(target, ec);
            if (ec) {
                std::cerr << "Error: cannot clear " << target << ": " << ec.message() << std::endl;
                return 1;
            }
        } else if (fs::exists(target / bindir / py_exe, ec) ||
                   fs::exists(target / "pyvenv.cfg", ec)) {
            std::cerr << "Error: " << target << " already exists and is a virtual environment.\n";
            std::cerr << "Use --clear to recreate it.\n";
            return 1;
        }
    }

    // --- Step 3: Create directory structure ---
    fs::create_directories(target / bindir, ec);
    if (ec) {
        std::cerr << "Error creating " << (target / bindir) << ": " << ec.message() << std::endl;
        return 1;
    }

    fs::path libdir = target / libdir_short /
                      ("python" + info.version_major + "." + info.version_minor) /
                      "site-packages";
    fs::create_directories(libdir, ec);
    if (ec) {
        std::cerr << "Error creating " << libdir << ": " << ec.message() << std::endl;
        return 1;
    }

    // include directory
    fs::path incdir = target / "include";
    fs::create_directories(incdir, ec);

    // --- Step 4: Create Python interpreter symlink/copy ---
    fs::path python_target = target / bindir / py_exe;
    fs::path python_source = info.executable;

    if (opts.symlinks && plt != Platform::Windows) {
        // Symlink the interpreter
        if (fs::exists(python_target, ec)) fs::remove(python_target, ec);
        fs::create_symlink(python_source, python_target, ec);
        if (ec) {
            // Fall back to copy
            std::cerr << "Warning: cannot symlink, copying instead: " << ec.message() << std::endl;
            fs::copy(python_source, python_target,
                     fs::copy_options::overwrite_existing, ec);
        }
    } else {
        fs::copy(python_source, python_target,
                 fs::copy_options::overwrite_existing, ec);
    }

    if (ec) {
        std::cerr << "Error: cannot create Python interpreter in venv: "
                  << ec.message() << std::endl;
        return 1;
    }
    make_executable(python_target);

    // Also create unversioned symlink (python -> python3)
    if (py_exe != std::string("python")) {
        fs::path python_link = target / bindir / "python";
        if (fs::exists(python_link, ec)) fs::remove(python_link, ec);
        fs::create_symlink(py_exe, python_link, ec);
    }

    // --- Step 5: Create pyvenv.cfg ---
    std::string cfg_content = generate_pyvenv_cfg(info, opts);
    try {
        write_text_file(target / "pyvenv.cfg", cfg_content);
    } catch (const std::exception& e) {
        std::cerr << "Error writing pyvenv.cfg: " << e.what() << std::endl;
        return 1;
    }

    // --- Step 6: Create activate scripts ---
    try {
        write_text_file(target / bindir / "activate",
                        generate_activate_script(info, target, plt));
        make_executable(target / bindir / "activate");

        write_text_file(target / bindir / "activate.fish",
                        generate_activate_fish(info, target, plt));
        write_text_file(target / bindir / "activate.csh",
                        generate_activate_csh(info, target, plt));
        write_text_file(target / bindir / "Activate.ps1",
                        generate_activate_ps1(info, target, plt));
    } catch (const std::exception& e) {
        std::cerr << "Error writing activate scripts: " << e.what() << std::endl;
        return 1;
    }

    // --- Step 7: Install pip if requested ---
    if (opts.with_pip) {
        // Install pip from the bundled ensurepip module
        std::string ensurepip_cmd =
            "\"" + python_target.string() + "\" -m ensurepip --upgrade --default-pip 2>&1";

        std::string ensurepip_out = run_and_capture(ensurepip_cmd);

        // Also install setuptools if requested
        if (opts.with_setuptools || opts.upgrade_deps) {
            std::string upgrade_cmd =
                "\"" + python_target.string() + "\" -m pip install --upgrade pip setuptools 2>&1";
            run_and_capture(upgrade_cmd);
        } else if (opts.upgrade_deps) {
            std::string upgrade_cmd =
                "\"" + python_target.string() + "\" -m pip install --upgrade pip 2>&1";
            run_and_capture(upgrade_cmd);
        }
    }

    return 0;
}

// ============================================================
// Query functions
// ============================================================

bool exists(const std::filesystem::path& path) {
    auto plt = detect_platform();
    return std::filesystem::exists(path / platform_bin_dir(plt) / platform_python_exe(plt)) ||
           std::filesystem::exists(path / "pyvenv.cfg");
}

std::optional<std::string> python_path(const std::filesystem::path& venv) {
    auto plt = detect_platform();
    auto p = venv / platform_bin_dir(plt) / platform_python_exe(plt);
    if (std::filesystem::exists(p)) return p.string();
    // Try unversioned
    p = venv / platform_bin_dir(plt) / "python";
    if (std::filesystem::exists(p)) return p.string();
    return std::nullopt;
}

std::optional<std::string> venv_version(const std::filesystem::path& venv) {
    auto py = python_path(venv);
    if (!py) return std::nullopt;

    std::string cmd = "\"" + *py + "\" --version 2>&1";
    std::string ver = run_and_capture(cmd);

    // Strip "Python " prefix
    std::string prefix = "Python ";
    if (ver.starts_with(prefix)) ver = ver.substr(prefix.size());

    return ver;
}

} // namespace yv::virtualenv
