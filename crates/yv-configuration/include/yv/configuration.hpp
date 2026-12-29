#pragma once

// yv-configuration.hpp: зонтичный заголовок крейта yv-configuration.
// Объединяет options.hpp, groups_extras.hpp, target_triple.hpp и структуру Configuration.

#include "yv/configuration/groups_extras.hpp"
#include "yv/configuration/options.hpp"
#include "yv/configuration/target_triple.hpp"
#include "yv/static.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace yv::configuration {

// ============================================================
// TorchBackend (обратная совместимость для старого кода)
// ============================================================

enum class TorchBackend : std::uint8_t {
    Cpu,
    Cu118,
    Cu121,
    Cu124,
    Rocm,
};

// ============================================================
// TrustedPublishing (совместимость: и enum, и флаг)
// ============================================================

struct TrustedPublishingConfig {
    TrustedPublishing mode{TrustedPublishing::Automatic};
    bool enabled = true;
    bool operator==(const TrustedPublishingConfig&) const = default;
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
    PrereleaseMode prerelease = PrereleaseMode::IfNecessary;
    PrereleaseMode prerelease_mode = PrereleaseMode::IfNecessary;
    ForkStrategy fork_strategy = ForkStrategy::Fewest;

    // Build
    BuildOptions build_options;
    LinkMode link_mode = LinkMode::Clone;
    BuildIsolation build_isolation = BuildIsolation::Isolated;

    // Python
    PythonPreference python_preference = PythonPreference::Managed;
    std::optional<std::string> python_managed_version;
    bool system_python = false;
    bool break_system_packages = false;

    // Concurrency
    Concurrency concurrency = concurrency_from_env();

    // Cache & offline
    std::optional<std::string> cache_dir;
    bool no_cache = false;
    bool offline = false;

    // Constraints / Overrides / Excludes
    Constraints constraints;
    Overrides overrides;
    Excludes excludes;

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

    // Dependency groups & Extras
    DependencyGroups dep_groups;
    ExtrasSpecification extras_spec;
    NoSources no_sources;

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
    bool no_sources_flag = false;

    // Required version for self-update
    std::optional<RequiredVersion> required_version;

    // Target triple
    TargetTriple target_triple;

    // Project build backend
    ProjectBuildBackend project_build_backend = ProjectBuildBackend::Uv;

    // Dry run
    DryRun dry_run = DryRun::Disabled;

    // Trusted publishing
    TrustedPublishing trusted_publishing = TrustedPublishing::Automatic;
    bool trusted_publishing_enabled = false;

    // Env file
    EnvFile env_file;

    // Native TLS / system certs
    bool native_tls = false;
    bool system_certs = false;

    // Insecure hosts
    std::vector<std::string> insecure_host;
    std::vector<TrustedHost> trusted_hosts;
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

    // Package options
    PackageOptions package_options;
};

} // namespace yv::configuration
