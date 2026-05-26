#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <cstdlib>
#include <unistd.h>
#include <algorithm>

namespace yv {

// ============================================================
// Help command — display help for yv and subcommands
// ============================================================

namespace {

/// Check if stdout is a terminal
bool is_terminal() {
    return isatty(STDOUT_FILENO);
}

/// Try to find a pager (less, more) from environment
std::string find_pager() {
    const char* pager_env = std::getenv("PAGER");
    if (pager_env && pager_env[0] != '\0') return pager_env;

    // Try less
    if (std::system("which less >/dev/null 2>&1") == 0) return "less -R";
    // Try more
    if (std::system("which more >/dev/null 2>&1") == 0) return "more";
    return "";
}

/// Display text through a pager
void page_output(const std::string& heading, const std::string& content) {
    std::string pager = find_pager();
    if (pager.empty()) {
        std::cout << content << std::endl;
        return;
    }

    std::string cmd = "echo '" + heading + "\n\n" + content + "' | " + pager;
    std::system(cmd.c_str());
}

/// Get help text for a specific command
std::string get_help_for(const std::vector<std::string>& query) {
    if (query.empty()) {
        return R"HELP(yv — An extremely fast Python package manager (C++ port of uv)

Usage: yv [OPTIONS] <COMMAND>

Commands:
  pip         Manage Python packages
  project     Manage Python projects and workspaces
  tool        Run and install commands from Python packages
  python      Manage Python versions and installations
  venv        Create a virtual environment
  publish     Publish a package to a registry
  cache       Manage the package cache
  self        Manage the yv installation
  auth        Manage registry authentication
  build       Build a Python package
  clean       Clean build artifacts
  help        Show help for a command
  diagnostics Show system diagnostics

Options:
  --verbose, -v    Enable verbose output
  --quiet, -q      Suppress output
  --no-color       Disable colored output
  --cache-dir DIR  Path to the cache directory
  --isolated       Run in isolated mode
  --no-progress    Hide all progress outputs
  --version        Show the version and exit

Use "yv help <command>" for more information on a specific command.
)HELP";
    }

    if (query[0] == "pip") {
        return R"HELP(Manage Python packages

Usage: yv pip [OPTIONS] <COMMAND>

Commands:
  install     Install packages
  uninstall   Uninstall packages
  list        List installed packages
  show        Show information about a package
  freeze      Output installed packages in requirements format
  check       Verify installed packages have compatible dependencies
  compile     Compile requirements into a locked file
  sync        Sync environment with requirements file
  tree        Display the dependency tree
  latest      Show latest available versions

Options:
  --index-url URL         Base URL of Python Package Index
  --extra-index-url URL   Extra URLs of package indexes
  --find-links URL        Additional URL to search for packages
  --no-build-isolation    Disable isolation when building source distributions
  --link-mode MODE        Method for linking packages (clone, copy, hardlink, symlink)
  --reinstall             Reinstall all packages
  --upgrade, -U           Upgrade packages
  --no-deps               Ignore package dependencies

Use "yv help pip <command>" for more information.
)HELP";
    }

    if (query[0] == "project") {
        return R"HELP(Manage Python projects and workspaces

Usage: yv project [OPTIONS] <COMMAND>

Commands:
  init        Initialize a new project
  add         Add dependencies to the project
  remove      Remove dependencies from the project
  sync        Sync project environment
  lock        Update the project lockfile
  run         Run a command or script
  tree        Display the project dependency tree
  export      Export the lockfile to requirements format
  audit       Audit dependencies for vulnerabilities
  format      Format Python source files
  version     Show or bump the project version

Options:
  --directory DIR   Change to directory before running commands
  --python VERSION  Python version requirement for the project
  --locked          Require lockfile is up-to-date
  --frozen          Require lockfile is unchanged
  --no-sync         Skip environment synchronization

Use "yv help project <command>" for more information.
)HELP";
    }

    if (query[0] == "tool") {
        return R"HELP(Run and install commands from Python packages

Usage: yv tool [OPTIONS] <COMMAND>

Commands:
  install     Install a tool provided by a Python package
  run         Run a tool from a Python package
  list        List installed tools
  uninstall   Uninstall a tool
  upgrade     Upgrade installed tools
  dir         Show the tool installation directory

Options:
  --from PACKAGE    Install from a specific package
  --with PACKAGE    Include extra dependencies when running
  --force           Force reinstall of tools

Use "yv help tool <command>" for more information.
)HELP";
    }

    if (query[0] == "python") {
        return R"HELP(Manage Python versions and installations

Usage: yv python [OPTIONS] <COMMAND>

Commands:
  install     Download and install Python versions
  list        List available Python installations
  find        Find a Python executable
  pin         Pin to a specific Python version
  dir         Show the Python installation directory
  uninstall   Uninstall Python versions

Options:
  --preview              Include pre-release Python versions
  --only-installed       Show only installed versions
  --all-versions         Show all available versions

Use "yv help python <command>" for more information.
)HELP";
    }

    return "No help available for: " + (query.empty() ? "?" : query[0]);
}

} // anonymous namespace

int cmd_help(const std::vector<std::string>& args) {
    // Parse the help query
    std::vector<std::string> query;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--no-pager") continue;
        query.push_back(args[i]);
    }

    bool no_pager = false;
    for (const auto& a : args) {
        if (a == "--no-pager") no_pager = true;
    }

    std::string heading = "yv help";
    if (!query.empty()) {
        heading += ": ";
        for (const auto& q : query) heading += q + " ";
    }

    std::string content = get_help_for(query);

    if (!no_pager && is_terminal()) {
        page_output(heading, content);
    } else {
        std::cout << heading << "\n\n" << content << std::endl;
    }

    return 0;
}

} // namespace yv
