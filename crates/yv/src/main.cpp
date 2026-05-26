#include "yv/version.h"
#include <CLI/CLI.hpp>
#include <iostream>
#include <string>
#include <vector>

// Forward declarations for all subcommands
namespace yv {
    int cmd_pip_install(const std::vector<std::string>& args);
    int cmd_pip_uninstall(const std::vector<std::string>& args);
    int cmd_pip_list(const std::vector<std::string>& args);
    int cmd_pip_show(const std::vector<std::string>& args);
    int cmd_pip_freeze(const std::vector<std::string>& args);
    int cmd_pip_check(const std::vector<std::string>& args);
    int cmd_pip_compile(const std::vector<std::string>& args);
    int cmd_pip_sync(const std::vector<std::string>& args);
    int cmd_pip_tree(const std::vector<std::string>& args);
    int cmd_pip_latest(const std::vector<std::string>& args);

    int cmd_project_init(const std::vector<std::string>& args);
    int cmd_project_add(const std::vector<std::string>& args);
    int cmd_project_remove(const std::vector<std::string>& args);
    int cmd_project_sync(const std::vector<std::string>& args);
    int cmd_project_lock(const std::vector<std::string>& args);
    int cmd_project_run(const std::vector<std::string>& args);
    int cmd_project_tree(const std::vector<std::string>& args);
    int cmd_project_export(const std::vector<std::string>& args);
    int cmd_project_audit(const std::vector<std::string>& args);
    int cmd_project_format(const std::vector<std::string>& args);

    int cmd_tool_install(const std::vector<std::string>& args);
    int cmd_tool_run(const std::vector<std::string>& args);
    int cmd_tool_list(const std::vector<std::string>& args);
    int cmd_tool_uninstall(const std::vector<std::string>& args);
    int cmd_tool_upgrade(const std::vector<std::string>& args);
    int cmd_tool_dir(const std::vector<std::string>& args);

    int cmd_python_install(const std::vector<std::string>& args);
    int cmd_python_list(const std::vector<std::string>& args);
    int cmd_python_find(const std::vector<std::string>& args);
    int cmd_python_pin(const std::vector<std::string>& args);
    int cmd_python_dir(const std::vector<std::string>& args);
    int cmd_python_uninstall(const std::vector<std::string>& args);

    int cmd_venv(const std::vector<std::string>& args);
    int cmd_publish(const std::vector<std::string>& args);
    int cmd_cache_clean(const std::vector<std::string>& args);
    int cmd_cache_dir(const std::vector<std::string>& args);
    int cmd_cache_prune(const std::vector<std::string>& args);
    int cmd_self_update(const std::vector<std::string>& args);
    int cmd_auth_login(const std::vector<std::string>& args);
    int cmd_auth_logout(const std::vector<std::string>& args);
    int cmd_auth_token(const std::vector<std::string>& args);

    int cmd_build_backend(const std::vector<std::string>& args);
    int cmd_build_frontend(const std::vector<std::string>& args);
    int cmd_clean(const std::vector<std::string>& args);
    int cmd_version(const std::vector<std::string>& args);
    int cmd_help(const std::vector<std::string>& args);
    int cmd_diagnostics(const std::vector<std::string>& args);

    // Version string

}

// ============================================================
// Setup all CLI subcommands
// ============================================================
void setup_pip_commands(CLI::App& app) {
    auto* pip = app.add_subcommand("pip", "Manage Python packages");

    auto* install = pip->add_subcommand("install", "Install packages");
    install->add_option("packages", "Packages to install")->required(false);
    install->add_option("-r,--requirement", "Install from requirements file");
    install->add_flag("-U,--upgrade", "Upgrade packages");
    install->add_flag("--no-deps", "Ignore package dependencies");
    install->add_option("--index-url", "Base URL of Python Package Index");
    install->add_option("--extra-index-url", "Extra URLs of package indexes");
    install->callback([&]() { yv::cmd_pip_install({}); });

    auto* uninstall = pip->add_subcommand("uninstall", "Uninstall packages");
    uninstall->add_option("packages", "Packages to uninstall")->required();
    uninstall->callback([&]() { yv::cmd_pip_uninstall({}); });

    auto* list_cmd = pip->add_subcommand("list", "List installed packages");
    list_cmd->add_flag("--editable", "List editable projects");
    list_cmd->add_flag("--outdated", "List outdated packages");
    list_cmd->add_option("--format", "Output format: columns, freeze, json");
    list_cmd->callback([&]() { yv::cmd_pip_list({}); });

    auto* show = pip->add_subcommand("show", "Show information about packages");
    show->add_option("packages", "Packages to show")->required();
    show->callback([&]() { yv::cmd_pip_show({}); });

    auto* freeze = pip->add_subcommand("freeze", "Output installed packages in requirements format");
    freeze->add_flag("--exclude-editable", "Exclude editable packages");
    freeze->callback([&]() { yv::cmd_pip_freeze({}); });

    auto* check = pip->add_subcommand("check", "Verify installed packages have compatible dependencies");
    check->callback([&]() { yv::cmd_pip_check({}); });

    auto* compile = pip->add_subcommand("compile", "Compile requirements into a locked file");
    compile->add_option("src_files", "Source requirements files");
    compile->add_option("-o,--output-file", "Output file");
    compile->add_flag("--generate-hashes", "Include distribution hashes");
    compile->add_flag("--no-emit-package", "Exclude specific packages");
    compile->add_option("--resolution", "Resolution strategy: highest, lowest, lowest-direct");
    compile->callback([&]() { yv::cmd_pip_compile({}); });

    auto* sync = pip->add_subcommand("sync", "Sync environment with requirements file");
    sync->add_option("src_files", "Source requirements files");
    sync->add_flag("--reinstall", "Reinstall all packages");
    sync->callback([&]() { yv::cmd_pip_sync({}); });

    auto* tree = pip->add_subcommand("tree", "Display the dependency tree");
    tree->add_flag("--invert", "Show reverse dependencies");
    tree->add_option("--depth", "Maximum display depth");
    tree->add_flag("--prune", "Prune the given package from display");
    tree->callback([&]() { yv::cmd_pip_tree({}); });

    auto* latest = pip->add_subcommand("latest", "Show latest available versions");
    latest->add_option("packages", "Packages to check");
    latest->callback([&]() { yv::cmd_pip_latest({}); });
}

void setup_project_commands(CLI::App& app) {
    auto* proj = app.add_subcommand("project", "Manage Python projects")->alias("proj");

    auto* init = proj->add_subcommand("init", "Initialize a new project");
    init->add_option("name", "Project name");
    init->add_option("--python", "Python version requirement");
    init->add_flag("--lib", "Create a library project");
    init->add_flag("--app", "Create an application project");
    init->add_flag("--no-readme", "Skip README generation");
    init->callback([&]() { yv::cmd_project_init({}); });

    auto* add = proj->add_subcommand("add", "Add dependencies to the project");
    add->add_option("packages", "Packages to add")->required();
    add->add_flag("--dev", "Add as development dependency");
    add->add_flag("--optional", "Add as optional dependency");
    add->add_option("--group", "Add to dependency group");
    add->add_option("--extra", "Add to named extra");
    add->callback([&]() { yv::cmd_project_add({}); });

    auto* remove = proj->add_subcommand("remove", "Remove dependencies");
    remove->add_option("packages", "Packages to remove")->required();
    remove->add_flag("--dev", "Remove from dev dependencies");
    remove->callback([&]() { yv::cmd_project_remove({}); });

    auto* sync_proj = proj->add_subcommand("sync", "Sync project environment");
    sync_proj->add_flag("--locked", "Require lockfile is up-to-date");
    sync_proj->add_flag("--frozen", "Require lockfile unchanged");
    sync_proj->callback([&]() { yv::cmd_project_sync({}); });

    auto* lock = proj->add_subcommand("lock", "Update the project lockfile");
    lock->add_flag("--locked", "Check lockfile is up-to-date");
    lock->add_flag("--upgrade", "Allow package upgrades");
    lock->callback([&]() { yv::cmd_project_lock({}); });

    auto* run = proj->add_subcommand("run", "Run a command or script");
    run->add_option("command", "Command to run");
    run->add_flag("--no-sync", "Skip environment sync");
    run->add_flag("--isolated", "Run in isolated environment");
    run->add_option("--with", "Include extra dependencies");
    run->callback([&]() { yv::cmd_project_run({}); });

    auto* tree_proj = proj->add_subcommand("tree", "Display project dependency tree");
    tree_proj->add_flag("--invert", "Show reverse dependencies");
    tree_proj->add_option("--depth", "Maximum depth");
    tree_proj->callback([&]() { yv::cmd_project_tree({}); });

    auto* export_cmd = proj->add_subcommand("export", "Export lockfile to requirements format");
    export_cmd->add_option("--format", "Export format: requirements-txt");
    export_cmd->add_option("-o,--output-file", "Output file");
    export_cmd->callback([&]() { yv::cmd_project_export({}); });

    auto* audit = proj->add_subcommand("audit", "Audit dependencies for vulnerabilities");
    audit->add_flag("--fix", "Apply fixes automatically");
    audit->callback([&]() { yv::cmd_project_audit({}); });

    auto* format_cmd = proj->add_subcommand("format", "Format Python source files");
    format_cmd->add_option("paths", "Paths to format");
    format_cmd->add_flag("--check", "Check only, do not modify files");
    format_cmd->callback([&]() { yv::cmd_project_format({}); });
}

void setup_tool_commands(CLI::App& app) {
    auto* tool = app.add_subcommand("tool", "Run and install commands from Python packages");

    auto* install = tool->add_subcommand("install", "Install a tool");
    install->add_option("package", "Package providing the tool")->required();
    install->add_option("--from", "Install from specific package");
    install->add_flag("--force", "Force reinstall");
    install->callback([&]() { yv::cmd_tool_install({}); });

    auto* run_tool = tool->add_subcommand("run", "Run a tool")->alias("tool");
    run_tool->add_option("command", "Command to run");
    run_tool->add_option("--from", "Run from specific package");
    run_tool->add_option("--with", "Include extra dependencies");
    run_tool->callback([&]() { yv::cmd_tool_run({}); });

    auto* list_tools = tool->add_subcommand("list", "List installed tools");
    list_tools->add_flag("--show-paths", "Show tool paths");
    list_tools->callback([&]() { yv::cmd_tool_list({}); });

    auto* uninstall_tool = tool->add_subcommand("uninstall", "Uninstall a tool");
    uninstall_tool->add_option("tool", "Tool to uninstall")->required();
    uninstall_tool->callback([&]() { yv::cmd_tool_uninstall({}); });

    auto* upgrade = tool->add_subcommand("upgrade", "Upgrade installed tools");
    upgrade->add_option("tools", "Tools to upgrade (all if omitted)");
    upgrade->callback([&]() { yv::cmd_tool_upgrade({}); });

    auto* dir_cmd = tool->add_subcommand("dir", "Show tool directory");
    dir_cmd->callback([&]() { yv::cmd_tool_dir({}); });
}

void setup_python_commands(CLI::App& app) {
    auto* py = app.add_subcommand("python", "Manage Python versions and installations");

    auto* install = py->add_subcommand("install", "Download and install Python versions");
    install->add_option("versions", "Python version(s) to install");
    install->add_flag("--preview", "Include pre-release versions");
    install->callback([&]() { yv::cmd_python_install({}); });

    auto* list_py = py->add_subcommand("list", "List available Python installations");
    list_py->add_flag("--all-versions", "Show all available versions");
    list_py->add_flag("--only-installed", "Show only installed versions");
    list_py->callback([&]() { yv::cmd_python_list({}); });

    auto* find = py->add_subcommand("find", "Find a Python executable");
    find->add_option("version", "Python version to find");
    find->callback([&]() { yv::cmd_python_find({}); });

    auto* pin = py->add_subcommand("pin", "Pin to a specific Python version");
    pin->add_option("version", "Version to pin");
    pin->callback([&]() { yv::cmd_python_pin({}); });

    auto* dir_py = py->add_subcommand("dir", "Show Python installation directory");
    dir_py->callback([&]() { yv::cmd_python_dir({}); });

    auto* uninstall_py = py->add_subcommand("uninstall", "Uninstall Python versions");
    uninstall_py->add_option("versions", "Versions to uninstall");
    uninstall_py->callback([&]() { yv::cmd_python_uninstall({}); });
}

void setup_other_commands(CLI::App& app) {
    auto* venv = app.add_subcommand("venv", "Create a virtual environment");
    std::string venv_path = ".venv";
    std::string venv_python;
    bool venv_seed = false, venv_relocatable = false;
    venv->add_option("path", venv_path, "Path to virtual environment");
    venv->add_option("--python", venv_python, "Python interpreter to use");
    venv->add_flag("--seed", venv_seed, "Install seed packages");
    venv->add_flag("--relocatable", venv_relocatable, "Make environment relocatable");
    venv->callback([&]() {
        std::vector<std::string> vargs;
        if (!venv_path.empty() && venv_path != ".venv") vargs.push_back(venv_path);
        if (!venv_python.empty()) { vargs.push_back("--python"); vargs.push_back(venv_python); }
        if (venv_seed) vargs.push_back("--seed");
        if (venv_relocatable) vargs.push_back("--relocatable");
        yv::cmd_venv(vargs);
    });

    auto* pub = app.add_subcommand("publish", "Publish a package to a registry");
    pub->add_option("path", "Path to package directory");
    pub->add_option("--repository", "Repository URL");
    pub->add_option("--token", "Authentication token");
    pub->callback([&]() { yv::cmd_publish({}); });

    auto* cache = app.add_subcommand("cache", "Manage the package cache");
    auto* clean = cache->add_subcommand("clean", "Clean the cache");
    clean->callback([&]() { yv::cmd_cache_clean({}); });
    auto* dir_cache = cache->add_subcommand("dir", "Show cache directory");
    dir_cache->callback([&]() { yv::cmd_cache_dir({}); });
    auto* prune = cache->add_subcommand("prune", "Remove unreachable cached objects");
    prune->add_option("--ci", "Optimize for CI environments");
    prune->callback([&]() { yv::cmd_cache_prune({}); });

    auto* self_cmd = app.add_subcommand("self", "Manage the yv installation");
    auto* update = self_cmd->add_subcommand("update", "Update yv to the latest version");
    update->add_option("--target-version", "Target version to update to");
    update->callback([&]() { yv::cmd_self_update({}); });

    auto* auth = app.add_subcommand("auth", "Manage registry authentication");
    auto* login = auth->add_subcommand("login", "Authenticate with a registry");
    login->add_option("registry", "Registry URL");
    login->add_option("--token", "Authentication token");
    login->add_option("--username", "Username for authentication");
    login->callback([&]() { yv::cmd_auth_login({}); });
    auto* logout = auth->add_subcommand("logout", "Remove authentication for a registry");
    logout->add_option("registry", "Registry URL");
    logout->callback([&]() { yv::cmd_auth_logout({}); });
    auto* token = auth->add_subcommand("token", "Show the auth token for a registry");
    token->add_option("registry", "Registry URL");
    token->callback([&]() { yv::cmd_auth_token({}); });

    auto* build = app.add_subcommand("build", "Build a Python package");
    auto* be = build->add_subcommand("build-backend", "Build using the build backend");
    be->add_option("src", "Source directory");
    be->add_option("-o,--out-dir", "Output directory");
    be->callback([&]() { yv::cmd_build_backend({}); });
    auto* fe = build->add_subcommand("build-frontend", "Build using a frontend");
    fe->add_option("src", "Source directory");
    fe->add_option("-o,--out-dir", "Output directory");
    fe->callback([&]() { yv::cmd_build_frontend({}); });

    auto* clean_cmd = app.add_subcommand("clean", "Clean build artifacts");
    clean_cmd->add_option("paths", "Paths to clean");
    clean_cmd->callback([&]() { yv::cmd_clean({}); });
}

// ============================================================
// Main entry point
// ============================================================
int main(int argc, char** argv) {
    CLI::App app{"yv - An extremely fast Python package manager (C++ port of uv)"};
    app.set_version_flag("--version", yv::VERSION);
    app.require_subcommand(1);

    // Global options
    app.add_flag("--verbose,-v", "Enable verbose output");
    app.add_flag("--quiet,-q", "Suppress output");
    app.add_flag("--no-color", "Disable colored output");
    app.add_option("--cache-dir", "Path to the cache directory");
    app.add_flag("--isolated", "Run in isolated mode (ignore config files)");
    app.add_option("--config-file", "Path to the yv config file");
    app.add_flag("--no-progress", "Hide all progress outputs");

    // Setup all subcommands
    setup_pip_commands(app);
    setup_project_commands(app);
    setup_tool_commands(app);
    setup_python_commands(app);
    setup_other_commands(app);

    // Help command
    auto* help = app.add_subcommand("help", "Show help for a command");
    help->add_option("command", "Command to get help for");
    help->callback([&]() { yv::cmd_help({}); });

    // Diagnostics
    auto* diag = app.add_subcommand("diagnostics", "Show system diagnostics");
    diag->callback([&]() { yv::cmd_diagnostics({}); });

    CLI11_PARSE(app, argc, argv);
    return 0;
}
