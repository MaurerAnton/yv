#pragma once

#include "yv/cli/global_args.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

namespace yv::cli {

// ============================================================
// Основные проектные команды
// ============================================================

struct RunArgs {
    std::vector<std::string> with;
    std::vector<std::string> with_editable;
    std::vector<std::filesystem::path> with_requirements;
    bool isolated = false;
    bool no_project = false;
    bool no_sync = false;
    bool locked = false;
    bool frozen = false;
    std::vector<std::filesystem::path> env_file;
    bool module = false;
    bool gui_script = false;
    bool script = false;
    std::optional<std::string> python;
    std::vector<std::string> extra;
    bool all_extras = false;
    std::vector<std::string> group;
    bool no_dev = false;
    bool only_dev = false;
    bool active = false;
    bool all_packages = false;
    bool package = false;
    bool no_editable = false;
    bool inexact = false;
    bool exact = false;
    std::vector<std::string> command;
    std::vector<std::string> passthrough_args;
};

struct InitArgs {
    std::optional<std::filesystem::path> path;
    std::optional<std::string> name;
    bool package = false;
    bool no_package = false;
    bool app = false;
    bool lib = false;
    bool script = false;
    bool bare = false;
    std::optional<std::string> description;
    bool no_readme = false;
    std::optional<VersionControlSystem> vcs;
    std::optional<ProjectBuildBackend> build_backend;
    std::optional<std::string> python;
    bool no_pin_python = false;
    bool no_workspace = false;
    std::optional<AuthorFrom> author_from;
};

struct AddArgs {
    std::vector<std::string> packages;
    std::optional<std::string> dev;
    std::optional<std::string> group;
    std::optional<std::string> optional;
    bool editable = false;
    bool raw = false;
    std::optional<AddBoundsKind> bounds;
    std::vector<std::string> rev;
    std::vector<std::string> tag;
    std::vector<std::string> branch;
    std::vector<std::filesystem::path> script;
    std::vector<std::filesystem::path> requirements;
    bool no_sync = false;
    bool frozen = false;
    bool locked = false;
    bool upgrade = false;
    std::optional<std::string> python;
    bool active = false;
    std::vector<std::string> index;
    std::optional<std::string> package;
};

struct RemoveArgs {
    std::vector<std::string> packages;
    std::optional<std::string> dev;
    std::optional<std::string> group;
    std::optional<std::string> optional;
    std::vector<std::filesystem::path> script;
    bool no_sync = false;
    bool frozen = false;
    bool locked = false;
    bool active = false;
    std::optional<std::string> package;
};

struct SyncArgs {
    bool locked = false;
    bool frozen = false;
    bool dry_run = false;
    bool no_dev = false;
    bool only_dev = false;
    std::vector<std::string> group;
    std::vector<std::string> no_group;
    bool all_groups = false;
    std::vector<std::string> only_group;
    std::vector<std::string> extra;
    bool all_extras = false;
    bool no_extra = false;
    bool inexact = false;
    bool exact = false;
    bool active = false;
    bool no_install_project = false;
    bool no_install_workspace = false;
    bool no_editable = false;
    std::optional<std::string> python;
    bool reinstall = false;
    bool upgrade = false;
    bool check = false;
    std::vector<std::filesystem::path> script;
    bool all_packages = false;
    bool package = false;
};

struct LockArgs {
    bool check = false;
    bool check_exists = false;
    bool locked = false;
    bool frozen = false;
    bool dry_run = false;
    bool upgrade = false;
    std::vector<std::string> upgrade_package;
    std::vector<std::filesystem::path> script;
    std::optional<std::string> python;
    ResolutionMode resolution = ResolutionMode::Highest;
    PrereleaseMode prerelease = PrereleaseMode::IfNecessary;
    ForkStrategy fork_strategy = ForkStrategy::Fewest;
    std::optional<std::string> exclude_newer;
    std::optional<std::filesystem::path> output_file;
};

struct ExportArgs {
    ExportFormat format = ExportFormat::RequirementsTxt;
    std::optional<std::filesystem::path> output_file;
    bool no_hashes = false;
    bool no_header = false;
    bool no_annotate = false;
    bool no_dev = false;
    bool only_dev = false;
    std::vector<std::string> group;
    bool all_groups = false;
    std::vector<std::string> extra;
    bool all_extras = false;
    bool frozen = false;
    bool locked = false;
    bool no_emit_project = false;
    bool no_emit_workspace = false;
    std::vector<std::string> no_emit_package;
    bool editable = false;
    bool no_editable = false;
    std::optional<std::filesystem::path> script;
    std::optional<std::string> package;
};

struct TreeArgs {
    std::optional<uint32_t> depth;
    bool invert = false;
    std::vector<std::string> prune;
    std::vector<std::string> package;
    bool no_dedupe = false;
    bool outdated = false;
    bool show_sizes = false;
    bool universal = false;
    bool locked = false;
    bool frozen = false;
    bool no_dev = false;
    std::vector<std::string> group;
    bool all_groups = false;
    std::vector<std::string> extra;
    bool all_extras = false;
    std::optional<std::string> python;
    std::vector<std::filesystem::path> script;
    TreeFormat format = TreeFormat::Text;
};

struct VersionArgs {
    std::optional<std::string> value;
    std::optional<VersionBump> bump;
    bool short_format = false;
    VersionOutputFormat output_format = VersionOutputFormat::Text;
    bool dry_run = false;
    bool frozen = false;
    bool locked = false;
    bool no_sync = false;
};

struct FormatArgs {
    std::vector<std::filesystem::path> paths;
    bool check = false;
    bool diff = false;
    bool show_version = false;
};

struct AuditArgs {
    bool locked = false;
    bool frozen = false;
    std::vector<std::string> ignore_vulnerability;
    bool ignore_unfixed = false;
    AuditOutputFormat output_format = AuditOutputFormat::Text;
    std::optional<std::string> service_url;
    bool no_dev = false;
    std::vector<std::string> group;
    bool all_groups = false;
    std::vector<std::string> extra;
    bool all_extras = false;
    std::optional<std::string> python;
};

// ============================================================
// Сборочные, публикационные и окруженческие команды
// ============================================================

struct BuildArgs {
    std::optional<std::filesystem::path> src;
    bool sdist = false;
    bool wheel = false;
    std::optional<std::filesystem::path> out_dir;
    std::vector<std::string> package;
    bool all_packages = false;
    bool list = false;
    bool no_build_isolation = false;
    bool no_build_logs = false;
    std::optional<std::string> python;
    std::vector<std::string> config_setting;
};

struct PublishArgs {
    std::vector<std::filesystem::path> files;
    std::optional<std::string> publish_url;
    std::optional<std::string> index;
    std::optional<std::string> token;
    std::optional<std::string> username;
    std::optional<std::string> password;
    std::optional<std::string> check_url;
    TrustedPublishing trusted_publishing = TrustedPublishing::Automatic;
    bool dry_run = false;
    bool no_attestations = false;
    bool skip_existing = false;
};

struct VenvArgs {
    std::optional<std::filesystem::path> path;
    std::optional<std::string> python;
    bool seed = false;
    bool relocatable = false;
    bool system_site_packages = false;
    std::optional<std::string> prompt;
    bool clear = false;
    bool allow_existing = false;
    bool no_project = false;
    LinkMode link_mode = LinkMode::Clone;
    std::optional<std::string> exclude_newer;
};

// ============================================================
// Команды pip
// ============================================================

struct PipCompileArgs {
    std::vector<std::string> src;
    std::optional<std::string> output_file;
    bool all_extras = false;
    std::vector<std::string> extra;
    bool no_deps = false;
    bool upgrade = false;
    bool generate_hashes = false;
    bool emit_index_url = false;
    bool emit_find_links = false;
    bool emit_marker_expression = false;
    PipCompileFormat format = PipCompileFormat::RequirementsTxt;
};

struct PipSyncArgs {
    std::vector<std::filesystem::path> src;
    bool dry_run = false;
    bool require_hashes = false;
    bool allow_empty_requirements = false;
    bool reinstall = false;
    SyncFormat format = SyncFormat::Text;
};

struct PipInstallArgs {
    std::vector<std::string> packages;
    std::vector<std::filesystem::path> requirements;
    std::vector<std::filesystem::path> editable;
    bool upgrade = false;
    bool no_deps = false;
    bool reinstall = false;
    bool force_reinstall = false;
    std::vector<std::string> python;
    bool system = false;
    bool break_system_packages = false;
    bool dry_run = false;
};

struct PipUninstallArgs {
    std::vector<std::string> packages;
    std::vector<std::filesystem::path> requirements;
    bool system = false;
    bool break_system_packages = false;
};

struct PipFreezeArgs {
    bool exclude_editable = false;
    bool exclude_requires_python = false;
    std::optional<std::string> python;
    bool strict = false;
};

struct PipListArgs {
    bool editable = false;
    bool exclude_editable = false;
    bool outdated = false;
    ListFormat format = ListFormat::Columns;
    std::vector<std::string> exclude;
    std::optional<std::string> python;
    bool strict = false;
};

struct PipShowArgs {
    std::vector<std::string> packages;
    std::optional<std::string> python;
    bool strict = false;
};

struct PipTreeArgs {
    std::optional<uint32_t> depth;
    std::vector<std::string> package;
    bool invert = false;
    bool outdated = false;
    bool no_dedupe = false;
    std::optional<std::string> python;
    bool strict = false;
};

struct PipCheckArgs {
    std::optional<std::string> python;
    bool strict = false;
};

struct PipDebugArgs {};

struct PipLatestArgs {
    std::optional<std::string> python;
    bool strict = false;
    ListFormat format = ListFormat::Columns;
};

// ============================================================
// Команды tool, python, cache, auth, workspace, self, misc
// ============================================================

struct ToolRunArgs {
    std::optional<std::string> from;
    std::vector<std::string> with;
    std::vector<std::string> with_editable;
    std::vector<std::filesystem::path> with_requirements;
    std::vector<std::filesystem::path> env_file;
    std::optional<std::string> python;
    bool isolated = false;
    bool no_project = false;
    bool no_config = false;
    bool no_sync = false;
    bool upgrade = false;
    std::vector<std::string> command;
    std::vector<std::string> passthrough_args;
};

struct ToolInstallArgs {
    std::optional<std::string> package;
    std::vector<std::string> packages;
    std::vector<std::string> from;
    std::vector<std::string> with;
    std::vector<std::string> with_editable;
    std::vector<std::filesystem::path> with_requirements;
    std::vector<std::filesystem::path> constraints;
    std::optional<std::string> python;
    bool force = false;
    bool editable = false;
    bool reinstall = false;
    bool upgrade = false;
    std::vector<std::string> reinstall_package;
};

struct ToolUpgradeArgs {
    std::vector<std::string> packages;
    bool all = false;
    bool reinstall = false;
    std::vector<std::string> reinstall_package;
};

struct ToolListArgs {
    bool show_paths = false;
    bool show_version = false;
    bool show_version_specifiers = false;
    bool show_python = false;
    bool show_size = false;
    std::vector<std::string> package;
};

struct ToolUninstallArgs {
    std::vector<std::string> packages;
    bool all = false;
};

struct ToolDirArgs {
    bool bin = false;
};

struct ToolUpdateShellArgs {};

struct PythonListArgs {
    bool all_versions = false;
    bool all = false;
    bool managed_python = false;
    bool system = false;
    bool only_installed = false;
    bool only_downloads = false;
    bool show_urls = false;
    std::optional<std::string> output_format;
};

struct PythonInstallArgs {
    std::vector<std::string> version;
    bool default_ = false;
    bool reinstall = false;
};

struct PythonFindArgs {
    std::vector<std::string> request;
};

struct PythonPinArgs {
    std::string request;
    bool no_version_flag = false;
};

struct PythonUninstallArgs {
    std::vector<std::string> version;
    bool all = false;
};

struct PythonUpgradeArgs {
    std::vector<std::string> version;
};

struct PythonCacheDirArgs {};
struct PythonUpdateShellArgs {};

struct CacheCleanArgs {
    std::vector<std::string> package;
};
struct CachePruneArgs {
    bool ci = false;
};
struct CacheDirArgs {};
struct CacheSizeArgs {
    CacheSizeOutputFormat output_format = CacheSizeOutputFormat::Auto;
};

struct AuthLoginArgs {
    std::optional<std::string> service;
    std::optional<std::string> username;
    std::optional<std::string> password;
    std::optional<std::string> token;
    bool keyring = false;
};

struct AuthLogoutArgs {
    std::optional<std::string> service;
    std::optional<std::string> username;
    bool all = false;
};

struct AuthTokenArgs {
    std::optional<std::string> service;
    bool username_only = false;
};

struct AuthDirArgs {};

struct WorkspaceDirArgs {};
struct WorkspaceListArgs {};
struct WorkspaceMetadataArgs {
    bool no_editable = false;
};

struct SelfVersionArgs {};
struct SelfUpdateArgs {
    std::vector<std::string> version;
    bool token = false;
    bool dry_run = false;
};

struct GenerateShellCompletionArgs {
    ShellKind shell = ShellKind::Bash;
};

struct BuildBackendArgs {
    std::string command;
    std::optional<std::filesystem::path> wheel_directory;
    std::optional<std::filesystem::path> metadata_directory;
    std::optional<std::filesystem::path> sdist_directory;
    std::vector<std::string> config_settings;
};

struct HelpArgs {
    std::vector<std::string> command;
};

// ============================================================
// Варианты подкоманд
// ============================================================

using PipCommand = std::variant<
    PipCompileArgs,
    PipSyncArgs,
    PipInstallArgs,
    PipUninstallArgs,
    PipFreezeArgs,
    PipListArgs,
    PipShowArgs,
    PipTreeArgs,
    PipCheckArgs,
    PipDebugArgs,
    PipLatestArgs>;

using ToolCommand = std::variant<
    ToolRunArgs,
    ToolInstallArgs,
    ToolUpgradeArgs,
    ToolListArgs,
    ToolUninstallArgs,
    ToolDirArgs,
    ToolUpdateShellArgs>;

using PythonCommand = std::variant<
    PythonListArgs,
    PythonInstallArgs,
    PythonFindArgs,
    PythonPinArgs,
    PythonCacheDirArgs,
    PythonUninstallArgs,
    PythonUpgradeArgs,
    PythonUpdateShellArgs>;

using CacheCommand = std::variant<
    CacheCleanArgs,
    CachePruneArgs,
    CacheDirArgs,
    CacheSizeArgs>;

using AuthCommand = std::variant<
    AuthLoginArgs,
    AuthLogoutArgs,
    AuthTokenArgs,
    AuthDirArgs>;

using WorkspaceCommand = std::variant<
    WorkspaceDirArgs,
    WorkspaceListArgs,
    WorkspaceMetadataArgs>;

using SelfCommand = std::variant<
    SelfVersionArgs,
    SelfUpdateArgs>;

using BuildBackendCommand = std::variant<
    BuildBackendArgs>;

using CommandVariant = std::variant<
    RunArgs,
    InitArgs,
    AddArgs,
    RemoveArgs,
    SyncArgs,
    LockArgs,
    ExportArgs,
    TreeArgs,
    VersionArgs,
    FormatArgs,
    AuditArgs,
    BuildArgs,
    PublishArgs,
    VenvArgs,
    PipCommand,
    ToolCommand,
    PythonCommand,
    CacheCommand,
    AuthCommand,
    WorkspaceCommand,
    SelfCommand,
    GenerateShellCompletionArgs,
    BuildBackendCommand,
    HelpArgs>;

// Результат разбора командной строки.
struct CliResult {
    GlobalArgs global;
    CommandVariant command;
    std::string subcommand_path;  // например "pip install", "tool run".
};

}  // namespace yv::cli
