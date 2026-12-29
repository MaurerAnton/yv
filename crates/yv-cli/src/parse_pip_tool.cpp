#include "parse_helpers.hpp"

#include <CLI/CLI.hpp>
#include <filesystem>
#include <string>
#include <vector>

namespace yv::cli::detail {

namespace {

// ------------------------------------------------------------
// Подкоманды `pip`
// ------------------------------------------------------------

PipCompileArgs parse_pip_compile(const std::vector<std::string>& tokens,
                                 GlobalArgs& global,
                                 const std::vector<std::string>& env,
                                 std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    apply_index_env(scope.index, env);

    PipCompileArgs args;
    CLI::App app{"Compile requirements into a locked set of outputs"};
    attach_globals(app, scope);
    app.add_option("src", args.src, "Include the given package or requirements file");
    app.add_option("-o,--output-file", args.output_file, "Write the compiled requirements to the specified file");
    app.add_flag("--all-extras", args.all_extras, "Include all optional dependencies");
    app.add_option("--extra", args.extra, "Include optional dependencies from the specified extra name");
    app.add_flag("--no-deps", args.no_deps, "Ignore package dependencies");
    app.add_flag("-U,--upgrade", args.upgrade, "Allow package upgrades");
    app.add_flag("--generate-hashes", args.generate_hashes, "Include distribution hashes");
    app.add_flag("--emit-index-url", args.emit_index_url, "Include index URLs in the output");
    app.add_flag("--emit-find-links", args.emit_find_links, "Include find-links entries in the output");
    app.add_flag("--emit-marker-expression", args.emit_marker_expression, "Emit a marker expression for the resolution");
    std::string fmt;
    app.add_option("--format", fmt, "Output format (requirements-txt|pylock)");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!fmt.empty()) {
        if (fmt == "requirements-txt") args.format = PipCompileFormat::RequirementsTxt;
        else if (fmt == "pylock") args.format = PipCompileFormat::Pylock;
        else error = "invalid value '" + fmt + "' for '--format'";
    }
    return args;
}

PipSyncArgs parse_pip_sync(const std::vector<std::string>& tokens,
                           GlobalArgs& global,
                           std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    scope.has_installer = true;

    PipSyncArgs args;
    CLI::App app{"Install packages from a requirements file"};
    attach_globals(app, scope);
    app.add_option("src", args.src, "Include the given package or requirements file");
    app.add_flag("--dry-run", args.dry_run, "Perform a dry run without writing to disk");
    app.add_flag("--require-hashes", args.require_hashes, "Require a hash to check each requirement against");
    app.add_flag("--allow-empty-requirements", args.allow_empty_requirements, "Allow sync of empty requirements");
    app.add_flag("--reinstall", args.reinstall, "Reinstall all packages");
    std::string fmt;
    app.add_option("--format", fmt, "Output format (text|json)");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!fmt.empty()) {
        if (fmt == "json") args.format = SyncFormat::Json;
        else if (fmt == "text") args.format = SyncFormat::Text;
        else error = "invalid value '" + fmt + "' for '--format'";
    }
    return args;
}

PipInstallArgs parse_pip_install(const std::vector<std::string>& tokens,
                                 GlobalArgs& global,
                                 const std::vector<std::string>& env,
                                 std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    scope.has_installer = true;
    apply_index_env(scope.index, env);

    PipInstallArgs args;
    CLI::App app{"Install packages into the current environment"};
    attach_globals(app, scope);
    app.add_option("packages", args.packages, "The packages to install")->required(false);
    app.add_option("-r,--requirement", args.requirements, "Install from the given requirements file");
    app.add_option("-e,--editable", args.editable, "Install the given package in editable mode");
    app.add_flag("-U,--upgrade", args.upgrade, "Allow package upgrades");
    app.add_flag("--no-deps", args.no_deps, "Ignore package dependencies");
    app.add_flag("--reinstall", args.reinstall, "Reinstall all packages");
    app.add_flag("--force-reinstall", args.force_reinstall, "Reinstall all packages even if up-to-date");
    app.add_option("--python", args.python, "The Python interpreter into which packages should be installed");
    app.add_flag("--system", args.system, "Install packages into the system Python environment");
    app.add_flag("--break-system-packages", args.break_system_packages, "Allow installing packages into system environment");
    app.add_flag("--dry-run", args.dry_run, "Perform a dry run without installing");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PipUninstallArgs parse_pip_uninstall(const std::vector<std::string>& tokens,
                                     GlobalArgs& global,
                                     std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    PipUninstallArgs args;
    CLI::App app{"Uninstall packages from the current environment"};
    attach_globals(app, scope);
    app.add_option("packages", args.packages, "The packages to uninstall")->required(false);
    app.add_option("-r,--requirement", args.requirements, "Uninstall all packages listed in requirements files");
    app.add_flag("--system", args.system, "Uninstall packages from the system Python environment");
    app.add_flag("--break-system-packages", args.break_system_packages, "Allow uninstalling from system environment");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PipFreezeArgs parse_pip_freeze(const std::vector<std::string>& tokens,
                               GlobalArgs& global,
                               std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    PipFreezeArgs args;
    CLI::App app{"List, in requirements format, packages installed in an environment"};
    attach_globals(app, scope);
    app.add_flag("--exclude-editable", args.exclude_editable, "Exclude editable package from output");
    app.add_flag("--exclude-requires-python", args.exclude_requires_python, "Exclude Requires-Python from output");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--strict", args.strict, "Validate the Python environment");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PipListArgs parse_pip_list(const std::vector<std::string>& tokens,
                           GlobalArgs& global,
                           std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    PipListArgs args;
    std::string fmt;
    CLI::App app{"List, in tabular format, packages installed in an environment"};
    attach_globals(app, scope);
    app.add_flag("-e,--editable", args.editable, "Only include editable projects");
    app.add_flag("--exclude-editable", args.exclude_editable, "Exclude any editable packages from output");
    app.add_flag("--outdated", args.outdated, "List outdated packages");
    app.add_option("--format", fmt, "Output format (columns|freeze|json)");
    app.add_option("--exclude", args.exclude, "Exclude the specified package(s) from the output");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--strict", args.strict, "Validate the Python environment");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!fmt.empty()) {
        auto parsed = parse_list_format(fmt);
        if (!parsed) {
            error = "invalid value '" + fmt + "' for '--format'";
            return {};
        }
        args.format = *parsed;
    }
    return args;
}

PipShowArgs parse_pip_show(const std::vector<std::string>& tokens,
                           GlobalArgs& global,
                           std::string& error) {
    GlobalScope scope{global};
    PipShowArgs args;
    CLI::App app{"Show information about one or more installed packages"};
    attach_globals(app, scope);
    app.add_option("packages", args.packages, "The packages to show");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--strict", args.strict, "Validate the Python environment");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PipTreeArgs parse_pip_tree(const std::vector<std::string>& tokens,
                           GlobalArgs& global,
                           std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    PipTreeArgs args;
    CLI::App app{"Display the dependency tree of the installed packages"};
    attach_globals(app, scope);
    app.add_option("--depth", args.depth, "Maximum display depth of the dependency tree");
    app.add_option("--package", args.package, "Display only the specified packages");
    app.add_flag("--invert", args.invert, "Reverse the dependency tree");
    app.add_flag("--outdated", args.outdated, "Show the latest available version of each package");
    app.add_flag("--no-dedupe", args.no_dedupe, "Do not de-duplicate repeated dependencies");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--strict", args.strict, "Validate the Python environment");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PipCheckArgs parse_pip_check(const std::vector<std::string>& tokens,
                             GlobalArgs& global,
                             std::string& error) {
    GlobalScope scope{global};
    PipCheckArgs args;
    CLI::App app{"Verify installed packages have compatible dependencies"};
    attach_globals(app, scope);
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--strict", args.strict, "Validate the Python environment");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PipDebugArgs parse_pip_debug(const std::vector<std::string>& tokens,
                             GlobalArgs& global,
                             std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    PipDebugArgs args;
    CLI::App app{"Display debug information about the environment"};
    attach_globals(app, scope);

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PipLatestArgs parse_pip_latest(const std::vector<std::string>& tokens,
                               GlobalArgs& global,
                               std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    PipLatestArgs args;
    std::string fmt;
    CLI::App app{"List packages with newer versions available"};
    attach_globals(app, scope);
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--strict", args.strict, "Validate the Python environment");
    app.add_option("--format", fmt, "Output format (columns|freeze|json)");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!fmt.empty()) {
        auto parsed = parse_list_format(fmt);
        if (!parsed) {
            error = "invalid value '" + fmt + "' for '--format'";
            return {};
        }
        args.format = *parsed;
    }
    return args;
}

// ------------------------------------------------------------
// Подкоманды `tool`
// ------------------------------------------------------------

ToolRunArgs parse_tool_run(const std::vector<std::string>& tokens,
                           GlobalArgs& global,
                           const std::vector<std::string>& env,
                           std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    apply_index_env(scope.index, env);

    ToolRunArgs args;
    CLI::App app{"Run a command provided by a Python package"};
    attach_globals(app, scope);
    app.add_option("--from", args.from, "Use the given package to provide the command");
    app.add_option("--with", args.with, "Include the given packages in the execution environment");
    app.add_option("--with-editable", args.with_editable, "Include the given packages in editable mode");
    app.add_option("--with-requirements", args.with_requirements, "Run with requirements from the given files");
    app.add_option("--env-file", args.env_file, "Load environment variables from a .env file");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--isolated", args.isolated, "Run in an isolated virtual environment");
    app.add_flag("--no-project", args.no_project, "Avoid discovering the project or workspace");
    app.add_flag("--no-config", args.no_config, "Avoid discovering configuration files");
    app.add_flag("--no-sync", args.no_sync, "Avoid syncing the virtual environment");
    app.add_flag("--upgrade", args.upgrade, "Allow package upgrades");

    parse_with_command_tail(app, tokens, scope, args.command, args.passthrough_args, error);
    return args;
}

ToolInstallArgs parse_tool_install(const std::vector<std::string>& tokens,
                                   GlobalArgs& global,
                                   const std::vector<std::string>& env,
                                   std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    apply_index_env(scope.index, env);

    ToolInstallArgs args;
    CLI::App app{"Install commands provided by a Python package"};
    attach_globals(app, scope);
    app.add_option("package", args.package, "The package to install on the command line");
    app.add_option("--from", args.from, "Use the given package to provide the command");
    app.add_option("--with", args.with, "Include the given packages in the execution environment");
    app.add_option("--with-editable", args.with_editable, "Include the given packages in editable mode");
    app.add_option("--with-requirements", args.with_requirements, "Include dependencies from the given files");
    app.add_option("-c,--constraint", args.constraints, "Constrain versions using the given constraints file");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--force", args.force, "Force installation of the tool");
    app.add_flag("-e,--editable", args.editable, "Install the package in editable mode");
    app.add_flag("--reinstall", args.reinstall, "Reinstall the tool");
    app.add_flag("--upgrade", args.upgrade, "Allow package upgrades");
    app.add_option("--reinstall-package", args.reinstall_package, "Reinstall a specific package");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

ToolUpgradeArgs parse_tool_upgrade(const std::vector<std::string>& tokens,
                                   GlobalArgs& global,
                                   const std::vector<std::string>& env,
                                   std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    apply_index_env(scope.index, env);

    ToolUpgradeArgs args;
    CLI::App app{"Upgrade installed tools"};
    attach_globals(app, scope);
    app.add_option("packages", args.packages, "The tool packages to upgrade");
    app.add_flag("--all", args.all, "Upgrade all installed tools");
    app.add_flag("--reinstall", args.reinstall, "Reinstall the tool");
    app.add_option("--reinstall-package", args.reinstall_package, "Reinstall a specific package");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

ToolListArgs parse_tool_list(const std::vector<std::string>& tokens,
                             GlobalArgs& global,
                             std::string& error) {
    GlobalScope scope{global};
    ToolListArgs args;
    CLI::App app{"List installed tools"};
    attach_globals(app, scope);
    app.add_flag("--show-paths", args.show_paths, "Show the path to each tool");
    app.add_flag("--show-version", args.show_version, "Show the version of each tool");
    app.add_flag("--show-version-specifiers", args.show_version_specifiers, "Show the version specifier for each tool");
    app.add_flag("--show-python", args.show_python, "Show the Python version used for each tool");
    app.add_flag("--show-size", args.show_size, "Show the size of each tool");
    app.add_option("package", args.package, "Only list the specified packages");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

ToolUninstallArgs parse_tool_uninstall(const std::vector<std::string>& tokens,
                                       GlobalArgs& global,
                                       std::string& error) {
    GlobalScope scope{global};
    ToolUninstallArgs args;
    CLI::App app{"Uninstall a tool"};
    attach_globals(app, scope);
    app.add_option("packages", args.packages, "The tool packages to uninstall");
    app.add_flag("--all", args.all, "Uninstall all installed tools");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

ToolDirArgs parse_tool_dir(const std::vector<std::string>& tokens,
                           GlobalArgs& global,
                           std::string& error) {
    GlobalScope scope{global};
    ToolDirArgs args;
    CLI::App app{"Show the uv tool directory"};
    attach_globals(app, scope);
    app.add_flag("--bin", args.bin, "Show the directory into which `uv tool` will install executables");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

ToolUpdateShellArgs parse_tool_update_shell(const std::vector<std::string>& tokens,
                                            GlobalArgs& global,
                                            std::string& error) {
    GlobalScope scope{global};
    ToolUpdateShellArgs args;
    CLI::App app{"Update the shell to include required executable directories"};
    attach_globals(app, scope);

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

}  // namespace

CommandVariant parse_pip_tool_command(const std::string& group,
                                      const std::vector<std::string>& tokens,
                                      GlobalArgs& global,
                                      const std::vector<std::string>& env,
                                      std::string& error,
                                      std::string& subcommand_path) {
    if (tokens.empty()) {
        error = "missing subcommand for '" + group + "'";
        return HelpArgs{};
    }
    const std::string& sub = tokens[0];
    std::vector<std::string> sub_tokens(tokens.begin() + 1, tokens.end());
    subcommand_path = group + " " + sub;

    if (group == "pip") {
        if (sub == "compile") return parse_pip_compile(sub_tokens, global, env, error);
        if (sub == "sync") return parse_pip_sync(sub_tokens, global, error);
        if (sub == "install") return parse_pip_install(sub_tokens, global, env, error);
        if (sub == "uninstall") return parse_pip_uninstall(sub_tokens, global, error);
        if (sub == "freeze") return parse_pip_freeze(sub_tokens, global, error);
        if (sub == "list") return parse_pip_list(sub_tokens, global, error);
        if (sub == "show") return parse_pip_show(sub_tokens, global, error);
        if (sub == "tree") return parse_pip_tree(sub_tokens, global, error);
        if (sub == "check") return parse_pip_check(sub_tokens, global, error);
        if (sub == "debug") return parse_pip_debug(sub_tokens, global, error);
        if (sub == "latest") return parse_pip_latest(sub_tokens, global, error);
        error = "unrecognized subcommand 'pip " + sub + "'";
        return HelpArgs{};
    }

    if (sub == "run") return parse_tool_run(sub_tokens, global, env, error);
    if (sub == "install") return parse_tool_install(sub_tokens, global, env, error);
    if (sub == "upgrade") return parse_tool_upgrade(sub_tokens, global, env, error);
    if (sub == "list") return parse_tool_list(sub_tokens, global, error);
    if (sub == "uninstall") return parse_tool_uninstall(sub_tokens, global, error);
    if (sub == "dir") return parse_tool_dir(sub_tokens, global, error);
    if (sub == "update-shell") return parse_tool_update_shell(sub_tokens, global, error);
    error = "unrecognized subcommand 'tool " + sub + "'";
    return HelpArgs{};
}

}  // namespace yv::cli::detail
