#pragma once

#include "yv/static.hpp"

#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <set>
#include <map>
#include <variant>
#include <cstdint>
#include <functional>
#include <algorithm>

namespace yv::configuration {

// ============================================================
// Sources: index URLs, extra indexes, find-links, trusted hosts
// ============================================================

struct Index {
    std::string name;           // Optional display name
    std::string url;            // Full URL
    bool explicit_ = false;     // Whether explicitly configured
    bool default_ = false;      // Whether this is the default index

    bool operator==(const Index& o) const { return url == o.url; }
    bool operator<(const Index& o) const { return url < o.url; }
};

struct IndexConfiguration {
    std::vector<Index> indexes;
    std::vector<std::string> find_links;        // --find-links URLs/paths
    std::vector<std::string> no_build;           // --no-build packages
    std::vector<std::string> no_build_package;   // --no-build-package
    std::vector<std::string> no_binary;          // --no-binary packages
    std::vector<std::string> no_binary_package;  // --no-binary-package
    std::vector<std::string> no_sources_package; // --no-sources-package
};

// ============================================================
// Source strategy for index resolution
// ============================================================

enum class IndexStrategy {
    /// Only the first matching index
    FirstIndex,
    /// The first index with the package, then stop (unsafe)
    UnsafeFirstMatch,
    /// All matching indexes, preferring the first (unsafe)
    UnsafeBestMatch,
};

// ============================================================
// Concurrency limits
// ============================================================

struct Concurrency {
    size_t downloads = 32;
    size_t builds = 16;
    size_t installs = 8;
};

// ============================================================
// Preview mode
// ============================================================

enum class PreviewMode {
    Disabled,
    Enabled,
};

// ============================================================
// Build options
// ============================================================

enum class BuildIsolation {
    Isolated,
    NoBuildIsolation,
};

struct BuildOptions {
    bool no_build_isolation = false;
    std::optional<std::string> extra_build_requires;
};

// ============================================================
// Link mode
// ============================================================

enum class LinkMode {
    Clone,       // Copy-on-write (reflink)
    Copy,        // Full copy
    Hardlink,    // Hard link
    Symlink,     // Symbolic link
};

// ============================================================
// Resolution strategy
// ============================================================

enum class ResolutionMode {
    /// Resolve the highest compatible version of each package
    Highest,
    /// Resolve the lowest compatible version of each package
    Lowest,
    /// Resolve the lowest compatible version of direct dependencies
    LowestDirect,
};

// ============================================================
// Prerelease strategy
// ============================================================

enum class PreReleaseMode {
    /// Disallow prereleases
    Disallow,
    /// Allow prereleases if all versions are prereleases
    IfNecessary,
    /// Allow prereleases if direct dependency has no stable version
    IfNecessaryOrExplicit,
    /// Allow prereleases explicitly
    Allow,
};

// ============================================================
// Fork strategy (universal resolution)
// ============================================================

enum class ForkStrategy {
    /// No special forking
    Off,
    /// Fork when markers diverge
    On,
    /// Fork aggressively
    Aggressive,
};

// ============================================================
// Python preference
// ============================================================

enum class PythonPreference {
    OnlyManaged,
    Managed,
    System,
    OnlySystem,
};

// ============================================================
// Export format
// ============================================================

enum class ExportFormat {
    RequirementsTxt,
};

// ============================================================
// Dependency groups
// ============================================================

struct DependencyGroups {
    std::set<std::string> include;
    std::set<std::string> exclude;
    bool no_default_groups = false;
    bool dev = false;
    bool no_dev = false;
};

// ============================================================
// Constraints / Overrides
// ============================================================

struct Constraints {
    std::vector<std::string> constraint_files;       // Paths to constraint files
    std::vector<std::string> build_constraint_files;  // Paths to build constraint files
    std::vector<std::string> override_files;           // Paths to override files
    std::vector<std::string> exclude_files;            // Paths to exclude files
};

// ============================================================
// Hash checking
// ============================================================

enum class HashCheckingMode {
    Disabled,
    Enabled,
    Required,
};

// ============================================================
// Authentication types
// ============================================================

enum class AuthPolicy {
    /// No authentication required
    AllowUnauthenticated,
    /// Require authentication
    RequireAuthenticated,
};

// ============================================================
// Keyring provider
// ============================================================

enum class KeyringProviderType {
    Disabled,
    Subprocess,
    Auto,
};

// ============================================================
// Editable mode
// ============================================================

enum class EditableMode {
    Editable,
    NoEditable,
};

// ============================================================
// Exclude newer
// ============================================================

struct ExcludeNewer {
    std::optional<std::string> datetime; // ISO 8601, e.g., "2024-01-01T00:00:00Z"
    bool relative = false;
};

// ============================================================
// Required version
// ============================================================

struct RequiredVersion {
    std::string spec; // semver/pip-style version spec
};

// ============================================================
// Name specifiers (--package filters)
// ============================================================

using NameSpecifiers = std::vector<std::string>;

// ============================================================
// Target triple (cross-compilation)
// ============================================================

struct TargetTriple {
    std::optional<std::string> triple;
};

// ============================================================
// Project build backend
// ============================================================

enum class ProjectBuildBackend {
    /// Default (setuptools for apps, hatchling for libs)
    Default,
    Setuptools,
    Hatchling,
    FlitCore,
    PDMBackend,
    Maturin,
    ScikitBuildCore,
};

// ============================================================
// Dry run
// ============================================================

enum class DryRun {
    Disabled,
    Enabled,
};

// ============================================================
// Trusted publishing
// ============================================================

struct TrustedPublishing {
    bool enabled = false;
};

// ============================================================
// Vcs (version control system) support
// ============================================================

enum class Vcs {
    Git,
    Hg,  // Mercurial
    Svn, // Subversion
    Bzr, // Bazaar
};

// ============================================================
// Install options (--reinstall, etc.)
// ============================================================

struct InstallOptions {
    bool reinstall = false;
    bool reinstall_package = false;
    std::vector<std::string> reinstall_packages;
    bool no_deps = false;
    bool refresh = false;
    std::vector<std::string> refresh_packages;
};

// ============================================================
// Package options
// ============================================================

struct PackageOptions {
    std::vector<std::string> packages; // --package
};

// ============================================================
// Extras
// ============================================================

struct ExtrasSpecification {
    std::vector<std::string> extras;  // --extra
    bool all_extras = false;          // --all-extras
    bool no_default_features = false; // --no-default-extras
};

// ============================================================
// Proxy URL
// ============================================================

struct ProxyUrl {
    std::optional<std::string> http;
    std::optional<std::string> https;
};

// ============================================================
// Env file
// ============================================================

struct EnvFile {
    std::optional<std::string> path; // --env-file path
};

// ============================================================
// Torch backend (for PyTorch-specific resolution)
// ============================================================

enum class TorchBackend {
    Cpu,
    Cu118,
    Cu121,
    Cu124,
    Rocm,
};

// ============================================================
// Main Configuration struct
// ============================================================

struct Configuration {
    // Sources
    IndexConfiguration index_config;

    // Strategy
    IndexStrategy index_strategy = IndexStrategy::FirstIndex;
    ResolutionMode resolution = ResolutionMode::Highest;
    PreReleaseMode prerelease = PreReleaseMode::IfNecessary;
    ForkStrategy fork_strategy = ForkStrategy::Off;

    // Build
    BuildOptions build_options;
    LinkMode link_mode = LinkMode::Clone;
    BuildIsolation build_isolation = BuildIsolation::Isolated;

    // Python
    PythonPreference python_preference = PythonPreference::Managed;
    std::optional<std::string> python_managed_version; // --python
    bool system_python = false;                         // --system
    bool break_system_packages = false;                 // --break-system-packages

    // Concurrency
    Concurrency concurrency;

    // Cache & offline
    std::optional<std::string> cache_dir;
    bool no_cache = false;
    bool offline = false;

    // Constraints
    Constraints constraints;

    // Hashes
    HashCheckingMode require_hashes = HashCheckingMode::Disabled;
    bool no_verify_hashes = false;

    // Excludes
    std::optional<ExcludeNewer> exclude_newer;

    // Authentication
    KeyringProviderType keyring_provider = KeyringProviderType::Auto;
    AuthPolicy auth_policy = AuthPolicy::AllowUnauthenticated;

    // Preview
    PreviewMode preview = PreviewMode::Disabled;

    // Dependency groups
    DependencyGroups dep_groups;

    // Editable
    EditableMode editable = EditableMode::Editable;

    // Proxy
    ProxyUrl proxy;

    // Install
    InstallOptions install_options;

    // Export
    ExportFormat export_format = ExportFormat::RequirementsTxt;

    // Misc flags
    bool no_sync = false;
    bool locked = false;
    bool frozen = false;
    bool no_config = false;
    bool no_system_config = false;
    bool isolated = false;
    bool compile_bytecode = false;
    bool no_progress = false;
    bool no_editable = false;
    bool no_sources = false;

    // Required version for self-update
    std::optional<RequiredVersion> required_version;

    // Target triple
    TargetTriple target_triple;

    // Project build backend
    ProjectBuildBackend project_build_backend = ProjectBuildBackend::Default;

    // Dry run
    DryRun dry_run = DryRun::Disabled;

    // Trusted publishing
    TrustedPublishing trusted_publishing;

    // Env file
    EnvFile env_file;

    // Native TLS / system certs
    bool native_tls = false;
    bool system_certs = false;

    // Insecure hosts
    std::vector<std::string> insecure_host;
    bool insecure_no_zip_validation = false;

    // Tool dir
    std::optional<std::string> tool_dir;
    std::optional<std::string> tool_bin_dir;
    std::optional<std::string> python_bin_dir;
    std::optional<std::string> python_install_dir;

    // Astral mirror
    std::optional<std::string> astral_mirror_url;
    std::optional<std::string> python_install_mirror;
    std::optional<std::string> pypy_install_mirror;

    // Credentials
    std::optional<std::string> credentials_dir;

    // Publish
    std::optional<std::string> publish_url;
    std::optional<std::string> publish_token;
    std::optional<std::string> publish_index;
    std::optional<std::string> publish_username;
    std::optional<std::string> publish_password;
    std::optional<std::string> publish_check_url;
    bool publish_no_attestations = false;

    // Self update
    std::optional<std::string> github_token;
};

// ============================================================
// Helper: load default concurrency from environment
// ============================================================
inline Concurrency concurrency_from_env() {
    Concurrency c;
    auto env_dl = yv::statics::parse_boolish_environment_variable(std::string(yv::statics::EnvVars::UV_CONCURRENT_DOWNLOADS));
    if (env_dl) {
        const char* dl = std::getenv(yv::statics::EnvVars::UV_CONCURRENT_DOWNLOADS.data());
        if (dl) {
            auto v = std::stoul(dl);
            if (v > 0) c.downloads = v;
        }
    }
    const char* bl = std::getenv(yv::statics::EnvVars::UV_CONCURRENT_BUILDS.data());
    if (bl) {
        auto v = std::stoul(bl);
        if (v > 0) c.builds = v;
    }
    const char* in = std::getenv(yv::statics::EnvVars::UV_CONCURRENT_INSTALLS.data());
    if (in) {
        auto v = std::stoul(in);
        if (v > 0) c.installs = v;
    }
    return c;
}

} // namespace yv::configuration
