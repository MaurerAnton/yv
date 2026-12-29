#include "yv/cli/types.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace yv::cli {

namespace {

// Приведение строки к нижнему регистру для устойчивого сравнения значений CLI.
std::string to_lower_ascii(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (unsigned char ch : input) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

bool equals_ci(std::string_view a, std::string_view b) {
    return to_lower_ascii(a) == to_lower_ascii(b);
}

}  // namespace

std::optional<ColorChoice> parse_color_choice(std::string_view value) {
    if (equals_ci(value, "auto")) return ColorChoice::Auto;
    if (equals_ci(value, "always")) return ColorChoice::Always;
    if (equals_ci(value, "never")) return ColorChoice::Never;
    return std::nullopt;
}

std::optional<PythonPreference> parse_python_preference(std::string_view value) {
    if (equals_ci(value, "only-managed")) return PythonPreference::OnlyManaged;
    if (equals_ci(value, "managed")) return PythonPreference::Managed;
    if (equals_ci(value, "system")) return PythonPreference::System;
    if (equals_ci(value, "only-system")) return PythonPreference::OnlySystem;
    return std::nullopt;
}

std::optional<PythonDownloads> parse_python_downloads(std::string_view value) {
    if (equals_ci(value, "automatic")) return PythonDownloads::Automatic;
    if (equals_ci(value, "manual")) return PythonDownloads::Manual;
    if (equals_ci(value, "never")) return PythonDownloads::Never;
    return std::nullopt;
}

std::optional<IndexStrategy> parse_index_strategy(std::string_view value) {
    if (equals_ci(value, "first-index")) return IndexStrategy::FirstIndex;
    if (equals_ci(value, "unsafe-first-match")) return IndexStrategy::UnsafeFirstMatch;
    if (equals_ci(value, "unsafe-best-match")) return IndexStrategy::UnsafeBestMatch;
    return std::nullopt;
}

std::optional<KeyringProviderType> parse_keyring_provider(std::string_view value) {
    if (equals_ci(value, "disabled")) return KeyringProviderType::Disabled;
    if (equals_ci(value, "subprocess")) return KeyringProviderType::Subprocess;
    if (equals_ci(value, "import")) return KeyringProviderType::Import;
    return std::nullopt;
}

std::optional<ResolutionMode> parse_resolution_mode(std::string_view value) {
    if (equals_ci(value, "highest")) return ResolutionMode::Highest;
    if (equals_ci(value, "lowest")) return ResolutionMode::Lowest;
    if (equals_ci(value, "lowest-direct")) return ResolutionMode::LowestDirect;
    return std::nullopt;
}

std::optional<PrereleaseMode> parse_prerelease_mode(std::string_view value) {
    if (equals_ci(value, "disallow")) return PrereleaseMode::Disallow;
    if (equals_ci(value, "allow")) return PrereleaseMode::Allow;
    if (equals_ci(value, "if-necessary")) return PrereleaseMode::IfNecessary;
    if (equals_ci(value, "explicit")) return PrereleaseMode::Explicit;
    if (equals_ci(value, "if-necessary-or-explicit")) return PrereleaseMode::IfNecessaryOrExplicit;
    return std::nullopt;
}

std::optional<ForkStrategy> parse_fork_strategy(std::string_view value) {
    if (equals_ci(value, "fewest")) return ForkStrategy::Fewest;
    if (equals_ci(value, "requires-python")) return ForkStrategy::RequiresPython;
    return std::nullopt;
}

std::optional<LinkMode> parse_link_mode(std::string_view value) {
    if (equals_ci(value, "clone")) return LinkMode::Clone;
    if (equals_ci(value, "copy")) return LinkMode::Copy;
    if (equals_ci(value, "hardlink")) return LinkMode::Hardlink;
    if (equals_ci(value, "symlink")) return LinkMode::Symlink;
    return std::nullopt;
}

std::optional<TorchMode> parse_torch_mode(std::string_view value) {
    if (equals_ci(value, "auto")) return TorchMode::Auto;
    if (equals_ci(value, "cpu")) return TorchMode::Cpu;
    if (equals_ci(value, "cu118")) return TorchMode::Cu118;
    if (equals_ci(value, "cu124")) return TorchMode::Cu124;
    if (equals_ci(value, "cu126")) return TorchMode::Cu126;
    if (equals_ci(value, "cu128")) return TorchMode::Cu128;
    if (equals_ci(value, "cu129")) return TorchMode::Cu129;
    if (equals_ci(value, "cu130")) return TorchMode::Cu130;
    if (equals_ci(value, "rocm6.3")) return TorchMode::Rocm63;
    if (equals_ci(value, "rocm6.4")) return TorchMode::Rocm64;
    if (equals_ci(value, "rocm6.5")) return TorchMode::Rocm65;
    return std::nullopt;
}

std::optional<ExportFormat> parse_export_format(std::string_view value) {
    if (equals_ci(value, "requirements-txt") || equals_ci(value, "requirements.txt")) {
        return ExportFormat::RequirementsTxt;
    }
    if (equals_ci(value, "pylock")) return ExportFormat::Pylock;
    if (equals_ci(value, "cyclonedx1.5") || equals_ci(value, "cyclonedx-1.5")) {
        return ExportFormat::CycloneDx15;
    }
    return std::nullopt;
}

std::optional<AuditOutputFormat> parse_audit_output_format(std::string_view value) {
    if (equals_ci(value, "text")) return AuditOutputFormat::Text;
    if (equals_ci(value, "json")) return AuditOutputFormat::Json;
    if (equals_ci(value, "sarif")) return AuditOutputFormat::Sarif;
    return std::nullopt;
}

std::optional<VersionBump> parse_version_bump(std::string_view value) {
    if (equals_ci(value, "major")) return VersionBump::Major;
    if (equals_ci(value, "minor")) return VersionBump::Minor;
    if (equals_ci(value, "patch")) return VersionBump::Patch;
    if (equals_ci(value, "stable")) return VersionBump::Stable;
    if (equals_ci(value, "alpha")) return VersionBump::Alpha;
    if (equals_ci(value, "beta")) return VersionBump::Beta;
    if (equals_ci(value, "rc")) return VersionBump::Rc;
    if (equals_ci(value, "post")) return VersionBump::Post;
    if (equals_ci(value, "dev")) return VersionBump::Dev;
    return std::nullopt;
}

std::optional<ListFormat> parse_list_format(std::string_view value) {
    if (equals_ci(value, "columns")) return ListFormat::Columns;
    if (equals_ci(value, "freeze")) return ListFormat::Freeze;
    if (equals_ci(value, "json")) return ListFormat::Json;
    return std::nullopt;
}

std::optional<ShellKind> parse_shell_kind(std::string_view value) {
    if (equals_ci(value, "bash")) return ShellKind::Bash;
    if (equals_ci(value, "zsh")) return ShellKind::Zsh;
    if (equals_ci(value, "fish")) return ShellKind::Fish;
    if (equals_ci(value, "elvish")) return ShellKind::Elvish;
    if (equals_ci(value, "powershell")) return ShellKind::PowerShell;
    if (equals_ci(value, "nushell")) return ShellKind::NuShell;
    return std::nullopt;
}

std::optional<AddBoundsKind> parse_add_bounds(std::string_view value) {
    if (equals_ci(value, "lower")) return AddBoundsKind::Lower;
    if (equals_ci(value, "major")) return AddBoundsKind::Major;
    if (equals_ci(value, "minor")) return AddBoundsKind::Minor;
    if (equals_ci(value, "exact")) return AddBoundsKind::Exact;
    if (equals_ci(value, "disallow")) return AddBoundsKind::Disallow;
    return std::nullopt;
}

std::optional<ProjectBuildBackend> parse_build_backend_name(std::string_view value) {
    if (equals_ci(value, "uv")) return ProjectBuildBackend::Uv;
    if (equals_ci(value, "uv_build") || equals_ci(value, "uv-build")) return ProjectBuildBackend::UvBuild;
    if (equals_ci(value, "hatchling")) return ProjectBuildBackend::Hatchling;
    if (equals_ci(value, "flit")) return ProjectBuildBackend::Flit;
    if (equals_ci(value, "setuptools")) return ProjectBuildBackend::Setuptools;
    if (equals_ci(value, "maturin")) return ProjectBuildBackend::Maturin;
    if (equals_ci(value, "pdm")) return ProjectBuildBackend::Pdm;
    if (equals_ci(value, "poetry")) return ProjectBuildBackend::Poetry;
    if (equals_ci(value, "none")) return ProjectBuildBackend::None;
    return std::nullopt;
}

std::optional<TrustedPublishing> parse_trusted_publishing(std::string_view value) {
    if (equals_ci(value, "automatic")) return TrustedPublishing::Automatic;
    if (equals_ci(value, "always")) return TrustedPublishing::Always;
    if (equals_ci(value, "never")) return TrustedPublishing::Never;
    return std::nullopt;
}

std::optional<AuthorFrom> parse_author_from(std::string_view value) {
    if (equals_ci(value, "auto")) return AuthorFrom::Auto;
    if (equals_ci(value, "none")) return AuthorFrom::None;
    return std::nullopt;
}

std::optional<VersionControlSystem> parse_vcs(std::string_view value) {
    if (equals_ci(value, "git")) return VersionControlSystem::Git;
    if (equals_ci(value, "none")) return VersionControlSystem::None;
    return std::nullopt;
}

std::string_view shell_kind_name(ShellKind kind) {
    switch (kind) {
        case ShellKind::Bash: return "bash";
        case ShellKind::Zsh: return "zsh";
        case ShellKind::Fish: return "fish";
        case ShellKind::Elvish: return "elvish";
        case ShellKind::PowerShell: return "powershell";
        case ShellKind::NuShell: return "nushell";
    }
    return "bash";
}

std::string_view color_choice_name(ColorChoice choice) {
    switch (choice) {
        case ColorChoice::Auto: return "auto";
        case ColorChoice::Always: return "always";
        case ColorChoice::Never: return "never";
    }
    return "auto";
}

std::string_view index_strategy_name(IndexStrategy strategy) {
    switch (strategy) {
        case IndexStrategy::FirstIndex: return "first-index";
        case IndexStrategy::UnsafeFirstMatch: return "unsafe-first-match";
        case IndexStrategy::UnsafeBestMatch: return "unsafe-best-match";
    }
    return "first-index";
}

std::string_view resolution_mode_name(ResolutionMode mode) {
    switch (mode) {
        case ResolutionMode::Highest: return "highest";
        case ResolutionMode::Lowest: return "lowest";
        case ResolutionMode::LowestDirect: return "lowest-direct";
    }
    return "highest";
}

std::string_view prerelease_mode_name(PrereleaseMode mode) {
    switch (mode) {
        case PrereleaseMode::Disallow: return "disallow";
        case PrereleaseMode::Allow: return "allow";
        case PrereleaseMode::IfNecessary: return "if-necessary";
        case PrereleaseMode::Explicit: return "explicit";
        case PrereleaseMode::IfNecessaryOrExplicit: return "if-necessary-or-explicit";
    }
    return "if-necessary";
}

std::string_view fork_strategy_name(ForkStrategy strategy) {
    switch (strategy) {
        case ForkStrategy::Fewest: return "fewest";
        case ForkStrategy::RequiresPython: return "requires-python";
    }
    return "fewest";
}

std::string_view link_mode_name(LinkMode mode) {
    switch (mode) {
        case LinkMode::Clone: return "clone";
        case LinkMode::Copy: return "copy";
        case LinkMode::Hardlink: return "hardlink";
        case LinkMode::Symlink: return "symlink";
    }
    return "clone";
}

std::string_view export_format_name(ExportFormat fmt) {
    switch (fmt) {
        case ExportFormat::RequirementsTxt: return "requirements-txt";
        case ExportFormat::Pylock: return "pylock";
        case ExportFormat::CycloneDx15: return "cyclonedx1.5";
    }
    return "requirements-txt";
}

std::string_view audit_output_format_name(AuditOutputFormat fmt) {
    switch (fmt) {
        case AuditOutputFormat::Text: return "text";
        case AuditOutputFormat::Json: return "json";
        case AuditOutputFormat::Sarif: return "sarif";
    }
    return "text";
}

std::string_view version_bump_name(VersionBump bump) {
    switch (bump) {
        case VersionBump::Major: return "major";
        case VersionBump::Minor: return "minor";
        case VersionBump::Patch: return "patch";
        case VersionBump::Stable: return "stable";
        case VersionBump::Alpha: return "alpha";
        case VersionBump::Beta: return "beta";
        case VersionBump::Rc: return "rc";
        case VersionBump::Post: return "post";
        case VersionBump::Dev: return "dev";
    }
    return "patch";
}

std::vector<std::string> split_comma_list(std::string_view input) {
    std::vector<std::string> result;
    std::size_t start = 0;
    while (start <= input.size()) {
        std::size_t comma = input.find(',', start);
        std::string_view part = (comma == std::string_view::npos)
                                    ? input.substr(start)
                                    : input.substr(start, comma - start);
        // Удаляем пробелы по краям.
        while (!part.empty() && std::isspace(static_cast<unsigned char>(part.front()))) {
            part.remove_prefix(1);
        }
        while (!part.empty() && std::isspace(static_cast<unsigned char>(part.back()))) {
            part.remove_suffix(1);
        }
        if (!part.empty()) {
            result.emplace_back(part);
        }
        if (comma == std::string_view::npos) break;
        start = comma + 1;
    }
    return result;
}

}  // namespace yv::cli
