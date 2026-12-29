#include "parse_helpers.hpp"

#include <CLI/CLI.hpp>
#include <filesystem>
#include <string>
#include <vector>

namespace yv::cli::detail {

namespace {

RunArgs parse_run(const std::vector<std::string>& tokens, GlobalArgs& global,
                  const std::vector<std::string>& env, std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    scope.has_installer = true;
    apply_index_env(scope.index, env);

    RunArgs args;
    CLI::App app{"Run a command or script"};
    attach_globals(app, scope);
    app.add_option("--with", args.with, "Include the given packages in the execution environment");
    app.add_option("--with-editable", args.with_editable, "Include the given packages in editable mode");
    app.add_option("--with-requirements", args.with_requirements, "Run with requirements from the given files");
    app.add_flag("--isolated", args.isolated, "Run in an isolated virtual environment");
    app.add_flag("--no-project", args.no_project, "Avoid discovering the project or workspace");
    app.add_flag("--no-sync", args.no_sync, "Avoid syncing the virtual environment");
    app.add_flag("--locked", args.locked, "Assert that the lockfile will remain unchanged");
    app.add_flag("--frozen", args.frozen, "Run without updating the lockfile");
    app.add_option("--env-file", args.env_file, "Load environment variables from a .env file");
    app.add_flag("-m,--module", args.module, "Run a Python module");
    app.add_flag("--gui-script", args.gui_script, "Run a Python script using the Windows GUI launcher");
    app.add_flag("--script", args.script, "Run the given Python script");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_option("--extra", args.extra, "Include optional dependencies from the specified extra name");
    app.add_flag("--all-extras", args.all_extras, "Include all optional dependencies");
    app.add_option("--group", args.group, "Include dependencies from the specified dependency group");
    app.add_flag("--no-dev", args.no_dev, "Omit the development dependency group");
    app.add_flag("--only-dev", args.only_dev, "Include only the development dependency group");
    app.add_flag("--active", args.active, "Prefer the active virtual environment");
    app.add_flag("--all-packages", args.all_packages, "Sync all packages in the workspace");
    app.add_flag("--package", args.package, "Sync the specified package");
    app.add_flag("--no-editable", args.no_editable, "Install any editable dependencies as non-editable");
    app.add_flag("--inexact", args.inexact, "Do not remove extraneous packages");
    app.add_flag("--exact", args.exact, "Perform an exact sync");

    parse_with_command_tail(app, tokens, scope, args.command, args.passthrough_args, error);
    return args;
}

InitArgs parse_init(const std::vector<std::string>& tokens, GlobalArgs& global,
                    std::string& error) {
    GlobalScope scope{global};
    InitArgs args;
    std::string vcs_raw, backend_raw, author_raw;

    CLI::App app{"Create a new project"};
    attach_globals(app, scope);
    app.add_option("path", args.path, "The path to use for the project");
    app.add_option("--name", args.name, "The name of the project");
    app.add_flag("--package", args.package, "Set up the project to be built as a Python package");
    app.add_flag("--no-package", args.no_package, "Do not set up the project to be built as a Python package");
    app.add_flag("--app", args.app, "Create a project for an application");
    app.add_flag("--lib", args.lib, "Create a project for a library");
    app.add_flag("--script", args.script, "Create a script");
    app.add_flag("--bare", args.bare, "Only create a pyproject.toml");
    app.add_option("--description", args.description, "Set the project description");
    app.add_flag("--no-readme", args.no_readme, "Do not create a README.md");
    app.add_option("--vcs", vcs_raw, "Initialize version control using the given VCS (git|none)");
    app.add_option("--build-backend", backend_raw, "Initialize a build-backend of choice");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--no-pin-python", args.no_pin_python, "Do not create a .python-version file");
    app.add_flag("--no-workspace", args.no_workspace, "Do not discover a workspace");
    app.add_option("--author-from", author_raw, "Fill in the author field (auto|none)");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!apply_enum_option(vcs_raw, args.vcs, "--vcs", parse_vcs, error)) return {};
    if (!apply_enum_option(backend_raw, args.build_backend, "--build-backend", parse_build_backend_name, error)) return {};
    if (!apply_enum_option(author_raw, args.author_from, "--author-from", parse_author_from, error)) return {};
    return args;
}

AddArgs parse_add(const std::vector<std::string>& tokens, GlobalArgs& global,
                  const std::vector<std::string>& env, std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    scope.has_installer = true;
    apply_index_env(scope.index, env);

    AddArgs args;
    std::string bounds_raw;
    CLI::App app{"Add dependencies to the project"};
    attach_globals(app, scope);
    app.add_option("packages", args.packages, "Packages to add")->required(false);
    app.add_option("--dev", args.dev, "Add the packages to the development dependency group");
    app.add_option("--group", args.group, "Add the packages to the specified dependency group");
    app.add_option("--optional", args.optional, "Add the packages to the specified optional dependency group");
    app.add_flag("-e,--editable", args.editable, "Add the packages as editable");
    app.add_flag("--raw", args.raw, "Add a dependency as provided without modifying");
    app.add_option("--bounds", bounds_raw, "The style of version specifier to use (lower|major|minor|exact|disallow)");
    app.add_option("--rev", args.rev, "Commit to use for a Git dependency");
    app.add_option("--tag", args.tag, "Tag to use for a Git dependency");
    app.add_option("--branch", args.branch, "Branch to use for a Git dependency");
    app.add_option("--script", args.script, "Add dependencies to a PEP 723 script");
    app.add_option("-r,--requirements", args.requirements, "Add all packages listed in requirements files");
    app.add_flag("--no-sync", args.no_sync, "Avoid syncing the virtual environment");
    app.add_flag("--frozen", args.frozen, "Add dependencies without updating the lockfile");
    app.add_flag("--locked", args.locked, "Assert that the lockfile will remain unchanged");
    app.add_flag("--upgrade", args.upgrade, "Allow package upgrades");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--active", args.active, "Prefer the active virtual environment");
    app.add_option("--index", args.index, "A list of URLs to use as package indexes");
    app.add_option("--package", args.package, "Add a dependency to a specific workspace member");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!apply_enum_option(bounds_raw, args.bounds, "--bounds", parse_add_bounds, error)) return {};
    return args;
}

RemoveArgs parse_remove(const std::vector<std::string>& tokens, GlobalArgs& global,
                        std::string& error) {
    GlobalScope scope{global};
    scope.has_resolver = true;
    scope.has_installer = true;
    RemoveArgs args;
    CLI::App app{"Remove dependencies from the project"};
    attach_globals(app, scope);
    app.add_option("packages", args.packages, "The names of packages to remove")->required(false);
    app.add_option("--dev", args.dev, "Remove the packages from the development dependency group");
    app.add_option("--group", args.group, "Remove the packages from the specified dependency group");
    app.add_option("--optional", args.optional, "Remove the packages from the specified optional dependency group");
    app.add_option("--script", args.script, "Remove dependencies from a PEP 723 script");
    app.add_flag("--no-sync", args.no_sync, "Avoid syncing the virtual environment");
    app.add_flag("--frozen", args.frozen, "Remove dependencies without updating the lockfile");
    app.add_flag("--locked", args.locked, "Assert that the lockfile will remain unchanged");
    app.add_flag("--active", args.active, "Prefer the active virtual environment");
    app.add_option("--package", args.package, "Remove a dependency from a specific workspace member");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

SyncArgs parse_sync(const std::vector<std::string>& tokens, GlobalArgs& global,
                    const std::vector<std::string>& env, std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    scope.has_installer = true;
    apply_index_env(scope.index, env);

    SyncArgs args;
    CLI::App app{"Update the project's environment"};
    attach_globals(app, scope);
    app.add_flag("--locked", args.locked, "Assert that the lockfile will remain unchanged");
    app.add_flag("--frozen", args.frozen, "Sync without updating the lockfile");
    app.add_flag("--dry-run", args.dry_run, "Perform a dry run without writing to disk");
    app.add_flag("--no-dev", args.no_dev, "Omit the development dependency group");
    app.add_flag("--only-dev", args.only_dev, "Include only the development dependency group");
    app.add_option("--group", args.group, "Include dependencies from the specified dependency group");
    app.add_option("--no-group", args.no_group, "Exclude dependencies from the specified dependency group");
    app.add_flag("--all-groups", args.all_groups, "Include dependencies from all dependency groups");
    app.add_option("--only-group", args.only_group, "Include only dependencies from the specified dependency group");
    app.add_option("--extra", args.extra, "Include optional dependencies from the specified extra name");
    app.add_flag("--all-extras", args.all_extras, "Include all optional dependencies");
    app.add_flag("--no-extra", args.no_extra, "Exclude optional dependencies");
    app.add_flag("--inexact", args.inexact, "Do not remove extraneous packages");
    app.add_flag("--exact", args.exact, "Perform an exact sync");
    app.add_flag("--active", args.active, "Prefer the active virtual environment");
    app.add_flag("--no-install-project", args.no_install_project, "Do not install the current project");
    app.add_flag("--no-install-workspace", args.no_install_workspace, "Do not install any workspace members");
    app.add_flag("--no-editable", args.no_editable, "Install any editable dependencies as non-editable");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--reinstall", args.reinstall, "Reinstall all packages");
    app.add_flag("--upgrade", args.upgrade, "Allow package upgrades");
    app.add_flag("--check", args.check, "Check if the environment is up-to-date");
    app.add_option("--script", args.script, "Sync dependencies from a PEP 723 script");
    app.add_flag("--all-packages", args.all_packages, "Sync all packages in the workspace");
    app.add_flag("--package", args.package, "Sync a specific package in the workspace");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

LockArgs parse_lock(const std::vector<std::string>& tokens, GlobalArgs& global,
                    std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    LockArgs args;
    std::string resolution_raw, prerelease_raw, fork_raw;

    CLI::App app{"Update the project's lockfile"};
    attach_globals(app, scope);
    app.add_flag("--check", args.check, "Check if the lockfile is up-to-date");
    app.add_flag("--check-exists", args.check_exists, "Assert that a lockfile already exists");
    app.add_flag("--locked", args.locked, "Assert that the lockfile will remain unchanged");
    app.add_flag("--frozen", args.frozen, "Write the lockfile without updating it");
    app.add_flag("--dry-run", args.dry_run, "Perform a dry run without writing to disk");
    app.add_flag("--upgrade", args.upgrade, "Allow package upgrades");
    app.add_option("--upgrade-package", args.upgrade_package, "Allow specific packages to be upgraded");
    app.add_option("--script", args.script, "Lock dependencies in a PEP 723 script");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_option("--resolution", resolution_raw, "The strategy to use when selecting between different versions");
    app.add_option("--prerelease", prerelease_raw, "The strategy to use when considering pre-release versions");
    app.add_option("--fork-strategy", fork_raw, "The strategy to use when selecting multiple versions");
    app.add_option("--exclude-newer", args.exclude_newer, "Limit candidate packages to those published before the given date");
    app.add_option("-o,--output-file", args.output_file, "Write the lockfile to the specified path");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!apply_enum_option(resolution_raw, args.resolution, "--resolution", parse_resolution_mode, error)) return {};
    if (!apply_enum_option(prerelease_raw, args.prerelease, "--prerelease", parse_prerelease_mode, error)) return {};
    if (!apply_enum_option(fork_raw, args.fork_strategy, "--fork-strategy", parse_fork_strategy, error)) return {};
    return args;
}

ExportArgs parse_export(const std::vector<std::string>& tokens, GlobalArgs& global,
                        std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    ExportArgs args;
    std::string format_raw;

    CLI::App app{"Export the lockfile to alternative formats"};
    attach_globals(app, scope);
    app.add_option("--format", format_raw, "The format to export to (requirements-txt|pylock|cyclonedx1.5)");
    app.add_option("-o,--output-file", args.output_file, "The path to write the exported requirements to");
    app.add_flag("--no-hashes", args.no_hashes, "Omit hashes in the generated output");
    app.add_flag("--no-header", args.no_header, "Exclude the generated header");
    app.add_flag("--no-annotate", args.no_annotate, "Exclude comments annotating alternative resolutions");
    app.add_flag("--no-dev", args.no_dev, "Omit the development dependency group");
    app.add_flag("--only-dev", args.only_dev, "Include only the development dependency group");
    app.add_option("--group", args.group, "Include dependencies from the specified dependency group");
    app.add_flag("--all-groups", args.all_groups, "Include dependencies from all dependency groups");
    app.add_option("--extra", args.extra, "Include optional dependencies from the specified extra name");
    app.add_flag("--all-extras", args.all_extras, "Include all optional dependencies");
    app.add_flag("--frozen", args.frozen, "Export without updating the lockfile");
    app.add_flag("--locked", args.locked, "Assert that the lockfile will remain unchanged");
    app.add_flag("--no-emit-project", args.no_emit_project, "Do not emit the current project");
    app.add_flag("--no-emit-workspace", args.no_emit_workspace, "Do not emit any workspace members");
    app.add_option("--no-emit-package", args.no_emit_package, "Do not emit the given package");
    app.add_flag("--editable", args.editable, "Export editable requirements");
    app.add_flag("--no-editable", args.no_editable, "Export all editable requirements as non-editable");
    app.add_option("--script", args.script, "Export dependencies from a PEP 723 script");
    app.add_option("--package", args.package, "Export dependencies for a specific workspace member");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!apply_enum_option(format_raw, args.format, "--format", parse_export_format, error)) return {};
    return args;
}

TreeArgs parse_tree(const std::vector<std::string>& tokens, GlobalArgs& global,
                    std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    TreeArgs args;
    CLI::App app{"Display the dependency tree"};
    attach_globals(app, scope);
    app.add_option("--depth", args.depth, "Maximum display depth of the dependency tree");
    app.add_flag("--invert", args.invert, "Reverse the dependency tree");
    app.add_option("--prune", args.prune, "Prune the given package from the display");
    app.add_option("--package", args.package, "Display only the specified packages");
    app.add_flag("--no-dedupe", args.no_dedupe, "Do not de-duplicate repeated dependencies");
    app.add_flag("--outdated", args.outdated, "Show the latest available version of each package");
    app.add_flag("--show-sizes", args.show_sizes, "Show compressed wheel sizes for packages");
    app.add_flag("--universal", args.universal, "Show the universal resolution");
    app.add_flag("--locked", args.locked, "Assert that the lockfile will remain unchanged");
    app.add_flag("--frozen", args.frozen, "Display without updating the lockfile");
    app.add_flag("--no-dev", args.no_dev, "Omit the development dependency group");
    app.add_option("--group", args.group, "Include dependencies from the specified dependency group");
    app.add_flag("--all-groups", args.all_groups, "Include dependencies from all dependency groups");
    app.add_option("--extra", args.extra, "Include optional dependencies from the specified extra name");
    app.add_flag("--all-extras", args.all_extras, "Include all optional dependencies");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_option("--script", args.script, "Display the dependency tree for a PEP 723 script");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

VersionArgs parse_version(const std::vector<std::string>& tokens, GlobalArgs& global,
                          std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    scope.has_installer = true;
    VersionArgs args;
    std::string bump_raw, out_fmt_raw;

    CLI::App app{"Display project versions or bump them"};
    attach_globals(app, scope);
    app.add_option("value", args.value, "Set the project version to the given value");
    app.add_option("--bump", bump_raw, "Bump the project version (major|minor|patch|stable|alpha|beta|rc|post|dev)");
    app.add_flag("--short", args.short_format, "Only display the version number");
    app.add_option("-o,--output-format", out_fmt_raw, "Output format (text|json)");
    app.add_flag("--dry-run", args.dry_run, "Do not write changes to disk");
    app.add_flag("--frozen", args.frozen, "Update version without updating the lockfile");
    app.add_flag("--locked", args.locked, "Assert that the lockfile will remain unchanged");
    app.add_flag("--no-sync", args.no_sync, "Avoid syncing the virtual environment");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!apply_enum_option(bump_raw, args.bump, "--bump", parse_version_bump, error)) return {};
    if (!out_fmt_raw.empty()) {
        if (out_fmt_raw == "text") args.output_format = VersionOutputFormat::Text;
        else if (out_fmt_raw == "json") args.output_format = VersionOutputFormat::Json;
        else {
            error = "invalid value '" + out_fmt_raw + "' for '--output-format'";
            return {};
        }
    }
    return args;
}

FormatArgs parse_format(const std::vector<std::string>& tokens, GlobalArgs& global,
                        std::string& error) {
    GlobalScope scope{global};
    FormatArgs args;
    CLI::App app{"Format Python code"};
    attach_globals(app, scope);
    app.add_option("paths", args.paths, "Paths to format");
    app.add_flag("--check", args.check, "Check if files are formatted without modifying them");
    app.add_flag("--diff", args.diff, "Show diff of formatting changes");
    app.add_flag("--version", args.show_version, "Show the version of the formatter");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

AuditArgs parse_audit(const std::vector<std::string>& tokens, GlobalArgs& global,
                      std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    AuditArgs args;
    std::string out_fmt_raw;

    CLI::App app{"Audit dependencies for known vulnerabilities"};
    attach_globals(app, scope);
    app.add_flag("--locked", args.locked, "Assert that the lockfile will remain unchanged");
    app.add_flag("--frozen", args.frozen, "Audit without updating the lockfile");
    app.add_option("--ignore-vulnerability", args.ignore_vulnerability, "Ignore the given vulnerability ID");
    app.add_flag("--ignore-unfixed", args.ignore_unfixed, "Ignore vulnerabilities without a fix");
    app.add_option("-o,--output-format", out_fmt_raw, "The format to use for the output (text|json|sarif)");
    app.add_option("--service-url", args.service_url, "The URL of the vulnerability service to query");
    app.add_flag("--no-dev", args.no_dev, "Omit the development dependency group");
    app.add_option("--group", args.group, "Include dependencies from the specified dependency group");
    app.add_flag("--all-groups", args.all_groups, "Include dependencies from all dependency groups");
    app.add_option("--extra", args.extra, "Include optional dependencies from the specified extra name");
    app.add_flag("--all-extras", args.all_extras, "Include all optional dependencies");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!apply_enum_option(out_fmt_raw, args.output_format, "--output-format", parse_audit_output_format, error)) return {};
    return args;
}

BuildArgs parse_build(const std::vector<std::string>& tokens, GlobalArgs& global,
                      std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    BuildArgs args;
    CLI::App app{"Build Python packages into source distributions and wheels"};
    attach_globals(app, scope);
    app.add_option("src", args.src, "The directory from which to build the distribution");
    app.add_flag("--sdist", args.sdist, "Build a source distribution");
    app.add_flag("--wheel", args.wheel, "Build a binary distribution (wheel)");
    app.add_option("-o,--out-dir", args.out_dir, "The output directory");
    app.add_option("--package", args.package, "Build a specific package in the workspace");
    app.add_flag("--all-packages", args.all_packages, "Build all packages in the workspace");
    app.add_flag("--list", args.list, "List available packages");
    app.add_flag("--no-build-isolation", args.no_build_isolation, "Disable isolation when building");
    app.add_flag("--no-build-logs", args.no_build_logs, "Hide logs from the build backend");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_option("-C,--config-setting", args.config_setting, "Settings to pass to the PEP 517 build backend");

    if (!run_parse(app, tokens, scope, error)) return {};
    return args;
}

PublishArgs parse_publish(const std::vector<std::string>& tokens, GlobalArgs& global,
                          std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    PublishArgs args;
    std::string trusted_raw;

    CLI::App app{"Upload distributions to an index"};
    attach_globals(app, scope);
    app.add_option("files", args.files, "The files to upload")->required(false);
    app.add_option("--publish-url", args.publish_url, "The URL of the upload endpoint");
    app.add_option("--index", args.index, "The name of an index in the configuration to use for publishing");
    app.add_option("-t,--token", args.token, "The token to use for publishing");
    app.add_option("-u,--username", args.username, "The username to use for publishing");
    app.add_option("-p,--password", args.password, "The password to use for publishing");
    app.add_option("--check-url", args.check_url, "Check an index URL for existing files to skip duplicate uploads");
    app.add_option("--trusted-publishing", trusted_raw, "Configure trusted publishing (automatic|always|never)");
    app.add_flag("--dry-run", args.dry_run, "Perform a dry run without publishing");
    app.add_flag("--no-attestations", args.no_attestations, "Disable attestations");
    app.add_flag("--skip-existing", args.skip_existing, "Skip already-existing files");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!trusted_raw.empty()) {
        auto parsed = parse_trusted_publishing(trusted_raw);
        if (!parsed) {
            error = "invalid value '" + trusted_raw + "' for '--trusted-publishing'";
            return {};
        }
        args.trusted_publishing = *parsed;
    }
    return args;
}

VenvArgs parse_venv(const std::vector<std::string>& tokens, GlobalArgs& global,
                    std::string& error) {
    GlobalScope scope{global};
    scope.has_index = true;
    scope.has_resolver = true;
    VenvArgs args;
    std::string link_mode_raw;

    CLI::App app{"Create a virtual environment"};
    attach_globals(app, scope);
    app.add_option("path", args.path, "The path to the virtual environment");
    app.add_option("-p,--python", args.python, "The Python interpreter to use");
    app.add_flag("--seed", args.seed, "Install seed packages into the virtual environment");
    app.add_flag("--relocatable", args.relocatable, "Make the virtual environment relocatable");
    app.add_flag("--system-site-packages", args.system_site_packages, "Give the virtual environment access to the system site-packages directory");
    app.add_option("--prompt", args.prompt, "Provide an alternative prompt prefix");
    app.add_flag("--clear", args.clear, "Remove any existing files or directories");
    app.add_flag("--allow-existing", args.allow_existing, "Preserve any existing files or directories");
    app.add_flag("--no-project", args.no_project, "Avoid discovering the project or workspace");
    app.add_option("--link-mode", link_mode_raw, "The method to use when installing packages (clone|copy|hardlink|symlink)");
    app.add_option("--exclude-newer", args.exclude_newer, "Limit candidate packages to those published before the given date");

    if (!run_parse(app, tokens, scope, error)) return {};
    if (!link_mode_raw.empty()) {
        auto parsed = parse_link_mode(link_mode_raw);
        if (!parsed) {
            error = "invalid value '" + link_mode_raw + "' for '--link-mode'";
            return {};
        }
        args.link_mode = *parsed;
    }
    return args;
}

}  // namespace

CommandVariant parse_project_command(const std::string& cmd,
                                     const std::vector<std::string>& tokens,
                                     GlobalArgs& global,
                                     const std::vector<std::string>& env,
                                     std::string& error,
                                     std::string& subcommand_path) {
    subcommand_path = cmd;
    if (cmd == "run") return parse_run(tokens, global, env, error);
    if (cmd == "init") return parse_init(tokens, global, error);
    if (cmd == "add") return parse_add(tokens, global, env, error);
    if (cmd == "remove") return parse_remove(tokens, global, error);
    if (cmd == "sync") return parse_sync(tokens, global, env, error);
    if (cmd == "lock") return parse_lock(tokens, global, error);
    if (cmd == "export") return parse_export(tokens, global, error);
    if (cmd == "tree") return parse_tree(tokens, global, error);
    if (cmd == "version") return parse_version(tokens, global, error);
    if (cmd == "format") return parse_format(tokens, global, error);
    if (cmd == "audit") return parse_audit(tokens, global, error);
    if (cmd == "build") return parse_build(tokens, global, error);
    if (cmd == "publish") return parse_publish(tokens, global, error);
    if (cmd == "venv") return parse_venv(tokens, global, error);
    error = "unrecognized project subcommand '" + cmd + "'";
    return HelpArgs{};
}

}  // namespace yv::cli::detail
