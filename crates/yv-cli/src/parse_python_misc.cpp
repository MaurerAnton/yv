#include "parse_helpers.hpp"

#include <CLI/CLI.hpp>
#include <filesystem>
#include <string>
#include <vector>

namespace yv::cli::detail {

namespace {

// ------------------------------------------------------------
// Подкоманды `python`
// ------------------------------------------------------------

PythonListArgs parse_python_list(const std::vector<std::string>& tokens,
                                 GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    PythonListArgs args;
    CLI::App app{"List available Python interpreters"};
    attach_globals(app, scope);
    app.add_flag("--all-versions", args.all_versions, "List all Python versions, including old ones");
    app.add_flag("--all", args.all, "List all Python versions");
    app.add_flag("--managed-python", args.managed_python, "Only include managed Python versions");
    app.add_flag("--system", args.system, "Only include system Python versions");
    app.add_flag("--only-installed", args.only_installed, "Only include installed Python versions");
    app.add_flag("--only-downloads", args.only_downloads, "Only include downloadable Python versions");
    app.add_flag("--show-urls", args.show_urls, "Show the URLs of available Python downloads");
    app.add_option("-o,--output-format", args.output_format, "Output format");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PythonInstallArgs parse_python_install(const std::vector<std::string>& tokens,
                                       GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    PythonInstallArgs args;
    CLI::App app{"Download and install Python versions"};
    attach_globals(app, scope);
    app.add_option("version", args.version, "The Python version(s) to install");
    app.add_flag("--default", args.default_, "Use as the default Python version");
    app.add_flag("--reinstall", args.reinstall, "Reinstall the requested Python version");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PythonFindArgs parse_python_find(const std::vector<std::string>& tokens,
                                 GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    PythonFindArgs args;
    CLI::App app{"Find a Python interpreter"};
    attach_globals(app, scope);
    app.add_option("request", args.request, "The Python request");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PythonPinArgs parse_python_pin(const std::vector<std::string>& tokens,
                               GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    PythonPinArgs args;
    CLI::App app{"Pin to a specific Python interpreter"};
    attach_globals(app, scope);
    app.add_option("request", args.request, "The Python request to pin")->required(true);
    app.add_flag("--no-version-flag", args.no_version_flag, "Do not add a version flag to the .python-version file");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PythonUninstallArgs parse_python_uninstall(const std::vector<std::string>& tokens,
                                           GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    PythonUninstallArgs args;
    CLI::App app{"Uninstall Python versions"};
    attach_globals(app, scope);
    app.add_option("version", args.version, "The Python version(s) to uninstall");
    app.add_flag("--all", args.all, "Uninstall all managed Python versions");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PythonUpgradeArgs parse_python_upgrade(const std::vector<std::string>& tokens,
                                       GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    PythonUpgradeArgs args;
    CLI::App app{"Upgrade installed Python versions"};
    attach_globals(app, scope);
    app.add_option("version", args.version, "The Python version(s) to upgrade");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

// ------------------------------------------------------------
// Подкоманды `cache`
// ------------------------------------------------------------

CacheCleanArgs parse_cache_clean(const std::vector<std::string>& tokens,
                                 GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    CacheCleanArgs args;
    CLI::App app{"Clear the cache, removing all or specific entries"};
    attach_globals(app, scope);
    app.add_option("package", args.package, "The package(s) to remove from the cache");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

CachePruneArgs parse_cache_prune(const std::vector<std::string>& tokens,
                                 GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    CachePruneArgs args;
    CLI::App app{"Prune all unreachable objects from the cache"};
    attach_globals(app, scope);
    app.add_flag("--ci", args.ci, "Optimize cache for CI environments");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

CacheDirArgs parse_cache_dir(const std::vector<std::string>& tokens,
                             GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    CacheDirArgs args;
    CLI::App app{"Show the cache directory path"};
    attach_globals(app, scope);
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

CacheSizeArgs parse_cache_size(const std::vector<std::string>& tokens,
                               GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    CacheSizeArgs args;
    std::string fmt;
    CLI::App app{"Show the total size of the cache"};
    attach_globals(app, scope);
    app.add_option("-o,--output-format", fmt, "Output format (auto|human|machine)");
    if (!run_parse(app, tokens, scope, error)) return {};
    if (!fmt.empty()) {
        if (fmt == "auto") args.output_format = CacheSizeOutputFormat::Auto;
        else if (fmt == "human") args.output_format = CacheSizeOutputFormat::Human;
        else if (fmt == "machine") args.output_format = CacheSizeOutputFormat::Machine;
        else error = "invalid value '" + fmt + "' for '--output-format'";
    }
    return args;
}

// ------------------------------------------------------------
// Подкоманды `auth`
// ------------------------------------------------------------

AuthLoginArgs parse_auth_login(const std::vector<std::string>& tokens,
                               GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    AuthLoginArgs args;
    CLI::App app{"Login to a service"};
    attach_globals(app, scope);
    app.add_option("service", args.service, "The service to authenticate against");
    app.add_option("-u,--username", args.username, "The username to authenticate with");
    app.add_option("-p,--password", args.password, "The password to authenticate with");
    app.add_option("--token", args.token, "The token to use for authentication");
    app.add_flag("--keyring", args.keyring, "Store credentials in the system keyring");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

AuthLogoutArgs parse_auth_logout(const std::vector<std::string>& tokens,
                                 GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    AuthLogoutArgs args;
    CLI::App app{"Logout of a service"};
    attach_globals(app, scope);
    app.add_option("service", args.service, "The service to logout from");
    app.add_option("-u,--username", args.username, "The username to logout");
    app.add_flag("--all", args.all, "Logout of all services");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

AuthTokenArgs parse_auth_token(const std::vector<std::string>& tokens,
                               GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    AuthTokenArgs args;
    CLI::App app{"Show the token for a service"};
    attach_globals(app, scope);
    app.add_option("service", args.service, "The service to show the token for");
    app.add_flag("--username-only", args.username_only, "Only show the username");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

AuthDirArgs parse_auth_dir(const std::vector<std::string>& tokens,
                           GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    AuthDirArgs args;
    CLI::App app{"Show the credentials storage directory"};
    attach_globals(app, scope);
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

// ------------------------------------------------------------
// Подкоманды `workspace`, `self`, `generate-shell-completion`, `build-backend`
// ------------------------------------------------------------

WorkspaceMetadataArgs parse_workspace_metadata(const std::vector<std::string>& tokens,
                                               GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    WorkspaceMetadataArgs args;
    CLI::App app{"Display workspace metadata as JSON"};
    attach_globals(app, scope);
    app.add_flag("--no-editable", args.no_editable, "Do not include editable workspace members");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

SelfUpdateArgs parse_self_update(const std::vector<std::string>& tokens,
                                 GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    SelfUpdateArgs args;
    CLI::App app{"Update yv"};
    attach_globals(app, scope);
    app.add_option("version", args.version, "Update to a specific version");
    app.add_flag("--token", args.token, "Authenticate when querying GitHub Releases");
    app.add_flag("--dry-run", args.dry_run, "Perform a dry run without updating");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

GenerateShellCompletionArgs parse_generate_shell_completion(const std::vector<std::string>& tokens,
                                                            GlobalArgs& global,
                                                            std::string& error) {
    GlobalScope scope{global};
    GenerateShellCompletionArgs args;
    std::string shell_raw;
    CLI::App app{"Generate shell completion scripts"};
    attach_globals(app, scope);
    app.add_option("shell", shell_raw, "The shell to generate completions for")->required(true);
    if (!run_parse(app, tokens, scope, error)) return {};
    auto parsed = parse_shell_kind(shell_raw);
    if (!parsed) {
        error = "invalid value '" + shell_raw + "' for 'shell'";
        return {};
    }
    args.shell = *parsed;
    return args;
}

BuildBackendArgs parse_build_backend(const std::string& sub,
                                     const std::vector<std::string>& tokens,
                                     GlobalArgs& global, std::string& error) {
    GlobalScope scope{global};
    BuildBackendArgs args;
    args.command = sub;
    CLI::App app{"PEP 517 build backend interface"};
    attach_globals(app, scope);
    app.add_option("--wheel-directory", args.wheel_directory, "The wheel directory");
    app.add_option("--metadata-directory", args.metadata_directory, "The metadata directory");
    app.add_option("--sdist-directory", args.sdist_directory, "The sdist directory");
    app.add_option("-C,--config-setting", args.config_settings, "Settings to pass to the build backend");
    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

}  // namespace

CommandVariant parse_python_misc_command(const std::string& cmd,
                                         const std::vector<std::string>& tokens,
                                         GlobalArgs& global,
                                         const std::vector<std::string>& env,
                                         std::string& error,
                                         std::string& subcommand_path) {
    (void)env;
    if (cmd == "generate-shell-completion") {
        subcommand_path = cmd;
        return parse_generate_shell_completion(tokens, global, error);
    }
    if (cmd == "build-backend") {
        if (tokens.empty()) {
            error = "missing subcommand for 'build-backend'";
            return HelpArgs{};
        }
        subcommand_path = "build-backend " + tokens[0];
        std::vector<std::string> rest(tokens.begin() + 1, tokens.end());
        return parse_build_backend(tokens[0], rest, global, error);
    }

    if (tokens.empty()) {
        error = "missing subcommand for '" + cmd + "'";
        return HelpArgs{};
    }
    const std::string& sub = tokens[0];
    std::vector<std::string> rest(tokens.begin() + 1, tokens.end());
    subcommand_path = cmd + " " + sub;

    if (cmd == "python") {
        if (sub == "list") return parse_python_list(rest, global, error);
        if (sub == "install") return parse_python_install(rest, global, error);
        if (sub == "find") return parse_python_find(rest, global, error);
        if (sub == "pin") return parse_python_pin(rest, global, error);
        if (sub == "dir") {
            GlobalScope scope{global};
            PythonCacheDirArgs args;
            CLI::App app{"Show the uv Python installation directory"};
            attach_globals(app, scope);
            run_parse(app, rest, scope, error);
            return args;
        }
        if (sub == "uninstall") return parse_python_uninstall(rest, global, error);
        if (sub == "upgrade") return parse_python_upgrade(rest, global, error);
        if (sub == "update-shell") {
            GlobalScope scope{global};
            PythonUpdateShellArgs args;
            CLI::App app{"Ensure that the Python executable directory is on PATH"};
            attach_globals(app, scope);
            run_parse(app, rest, scope, error);
            return args;
        }
        error = "unrecognized subcommand 'python " + sub + "'";
        return HelpArgs{};
    }

    if (cmd == "cache") {
        if (sub == "clean") return parse_cache_clean(rest, global, error);
        if (sub == "prune") return parse_cache_prune(rest, global, error);
        if (sub == "dir") return parse_cache_dir(rest, global, error);
        if (sub == "size") return parse_cache_size(rest, global, error);
        error = "unrecognized subcommand 'cache " + sub + "'";
        return HelpArgs{};
    }

    if (cmd == "auth") {
        if (sub == "login") return parse_auth_login(rest, global, error);
        if (sub == "logout") return parse_auth_logout(rest, global, error);
        if (sub == "token") return parse_auth_token(rest, global, error);
        if (sub == "dir") return parse_auth_dir(rest, global, error);
        error = "unrecognized subcommand 'auth " + sub + "'";
        return HelpArgs{};
    }

    if (cmd == "workspace") {
        if (sub == "dir") {
            GlobalScope scope{global};
            WorkspaceDirArgs args;
            CLI::App app{"Show the workspace directory"};
            attach_globals(app, scope);
            run_parse(app, rest, scope, error);
            return args;
        }
        if (sub == "list") {
            GlobalScope scope{global};
            WorkspaceListArgs args;
            CLI::App app{"List workspace members"};
            attach_globals(app, scope);
            run_parse(app, rest, scope, error);
            return args;
        }
        if (sub == "metadata") return parse_workspace_metadata(rest, global, error);
        error = "unrecognized subcommand 'workspace " + sub + "'";
        return HelpArgs{};
    }

    if (cmd == "self") {
        if (sub == "version") {
            GlobalScope scope{global};
            SelfVersionArgs args;
            CLI::App app{"Display the version of yv"};
            attach_globals(app, scope);
            run_parse(app, rest, scope, error);
            return args;
        }
        if (sub == "update") return parse_self_update(rest, global, error);
        error = "unrecognized subcommand 'self " + sub + "'";
        return HelpArgs{};
    }

    error = "unrecognized subcommand '" + cmd + "'";
    return HelpArgs{};
}

}  // namespace yv::cli::detail
