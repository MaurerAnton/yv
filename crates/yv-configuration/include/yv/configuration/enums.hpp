#pragma once

// yv-configuration/enums.hpp: перечисления и парсеры опций конфигурации (порт uv-configuration).

#include "yv/normalize.hpp"
#include "yv/pep440.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::configuration {

// ============================================================
// IndexStrategy / KeyringProviderType / LinkMode / BuildIsolation
// ============================================================

enum class IndexStrategy : std::uint8_t {
    FirstIndex,
    UnsafeFirstMatch,
    UnsafeBestMatch,
};

std::string_view index_strategy_to_string(IndexStrategy strategy) noexcept;
std::optional<IndexStrategy> parse_index_strategy(std::string_view s) noexcept;

enum class KeyringProviderType : std::uint8_t {
    Disabled,
    Subprocess,
    Auto,
};

std::string_view keyring_provider_to_string(KeyringProviderType type) noexcept;
std::optional<KeyringProviderType> parse_keyring_provider(std::string_view s) noexcept;

enum class LinkMode : std::uint8_t { Clone, Copy, Hardlink, Symlink };
enum class BuildIsolation : std::uint8_t { Isolated, NoBuildIsolation };
enum class PreviewMode : std::uint8_t { Disabled, Enabled };

enum class PythonPreference : std::uint8_t {
    OnlyManaged,
    Managed,
    System,
    OnlySystem,
};

// ============================================================
// DevMode / DryRun / EditableMode / ExportFormat / ForkStrategy
// ============================================================

enum class DevMode : std::uint8_t { Include, Only, Exclude };

std::optional<DevMode> dev_mode_from_args(bool dev, bool no_dev, bool only_dev) noexcept;
std::string_view dev_mode_as_flag(DevMode mode) noexcept;

enum class DryRun : std::uint8_t { Enabled, Check, Disabled };

inline DryRun dry_run_from_args(bool dry_run) noexcept {
    return dry_run ? DryRun::Enabled : DryRun::Disabled;
}

inline constexpr bool dry_run_enabled(DryRun mode) noexcept {
    return mode == DryRun::Enabled || mode == DryRun::Check;
}

enum class EditableMode : std::uint8_t {
    Editable,
    NonEditable,
    NoEditable = NonEditable,
};

std::string_view editable_keyword(EditableMode mode) noexcept;

enum class ExportFormat : std::uint8_t {
    RequirementsTxt,
    Pylock,
    CycloneDx15,
};

std::string_view export_format_to_string(ExportFormat format) noexcept;
std::optional<ExportFormat> parse_export_format(std::string_view s) noexcept;

enum class PipCompileFormat : std::uint8_t {
    RequirementsTxt,
    Pylock,
};

enum class ForkStrategy : std::uint8_t {
    Fewest,
    RequiresPython,
};

std::string_view fork_strategy_to_string(ForkStrategy strategy) noexcept;
std::optional<ForkStrategy> parse_fork_strategy(std::string_view s) noexcept;

// ============================================================
// ResolutionMode / PrereleaseMode / SourceStrategy / RequiredHashes
// ============================================================

enum class ResolutionMode : std::uint8_t {
    Highest,
    Lowest,
    LowestDirect,
};

std::string_view resolution_mode_to_string(ResolutionMode mode) noexcept;
std::optional<ResolutionMode> parse_resolution_mode(std::string_view s) noexcept;

enum class PrereleaseMode : std::uint8_t {
    Disallow,
    Allow,
    IfNecessary,
    Explicit,
    IfNecessaryOrExplicit,
};

std::string_view prerelease_mode_to_string(PrereleaseMode mode) noexcept;
std::optional<PrereleaseMode> parse_prerelease_mode(std::string_view s) noexcept;
bool prerelease_mode_allows_prereleases(PrereleaseMode mode) noexcept;
bool prerelease_mode_requires_prereleases(PrereleaseMode mode) noexcept;

enum class SourceStrategy : std::uint8_t {
    Enabled,
    Disabled,
};

enum class HashCheckingMode : std::uint8_t {
    Disabled,
    Enabled,
    Required,
    Verify = Enabled,
    Require = Required,
};

std::optional<HashCheckingMode> hash_checking_mode_from_args(
    std::optional<bool> require_hashes,
    std::optional<bool> verify_hashes) noexcept;
std::optional<HashCheckingMode> hash_checking_mode_from_requirements_txt(
    std::optional<HashCheckingMode> mode,
    bool require_hashes) noexcept;
bool hash_checking_is_require(HashCheckingMode mode) noexcept;

struct CompileBytecodeRequest {
    bool enabled{false};
    [[nodiscard]] constexpr bool is_enabled() const noexcept { return enabled; }
    bool operator==(const CompileBytecodeRequest&) const = default;
};

struct BreakSystemPackagesRequest {
    bool enabled{false};
    [[nodiscard]] constexpr bool is_enabled() const noexcept { return enabled; }
    bool operator==(const BreakSystemPackagesRequest&) const = default;
};

struct RequiredHashes {
    bool require = false;
    bool verify = true;
    bool operator==(const RequiredHashes&) const = default;
};

// ============================================================
// VersionControlSystem / ProjectBuildBackend / TrustedPublishing / OutputFormat
// ============================================================

enum class VersionControlSystem : std::uint8_t {
    Git,
    None,
};

enum class ProjectBuildBackend : std::uint8_t {
    Uv,
    Hatch,
    Flit,
    PDM,
    Poetry,
    Setuptools,
    Maturin,
    Scikit,
    Default = Uv,
    Hatchling = Hatch,
    FlitCore = Flit,
    PDMBackend = PDM,
    ScikitBuildCore = Scikit,
};

std::string_view project_build_backend_to_string(ProjectBuildBackend backend) noexcept;
std::optional<ProjectBuildBackend> parse_project_build_backend(std::string_view s) noexcept;

enum class TrustedPublishing : std::uint8_t {
    Automatic,
    Always,
    Never,
};

std::string_view trusted_publishing_to_string(TrustedPublishing mode) noexcept;
std::optional<TrustedPublishing> parse_trusted_publishing(std::string_view s) noexcept;

enum class OutputFormat : std::uint8_t {
    Text,
    Json,
};

// ============================================================
// LowerBound / AddBoundsKind
// ============================================================

enum class LowerBound : std::uint8_t {
    Lower,
    Major,
    Minor,
    Exact,
};

std::string_view lower_bound_to_string(LowerBound bound) noexcept;
yv::VersionSpecifiers lower_bound_specifiers(LowerBound bound, const yv::Version& version);

// ============================================================
// Прочие типы и утилиты
// ============================================================

enum class ColorOption : std::uint8_t { Auto, Always, Never };
enum class AnnotationStyle : std::uint8_t { Line, Split };
enum class DependencyMode : std::uint8_t { Transitive, Direct };
enum class Attestations : std::uint8_t { Automatic, Always, Never };
enum class AuthPolicy : std::uint8_t { AllowUnauthenticated, RequireAuthenticated };

struct ExcludeNewer {
    std::optional<std::string> datetime;
    bool relative = false;
    bool operator==(const ExcludeNewer&) const = default;
};

struct RequiredVersion {
    std::string spec;
    yv::VersionSpecifiers specifiers;

    RequiredVersion() = default;
    explicit RequiredVersion(std::string s);

    [[nodiscard]] bool contains(const yv::Version& version) const;
    [[nodiscard]] const yv::VersionSpecifiers& version_specifiers() const noexcept {
        return specifiers;
    }
    bool operator==(const RequiredVersion&) const = default;
};

RequiredVersion parse_required_version(std::string_view s);

using NameSpecifiers = std::vector<std::string>;

struct PackageOptions {
    std::vector<std::string> packages;
    bool operator==(const PackageOptions&) const = default;
};

} // namespace yv::configuration
