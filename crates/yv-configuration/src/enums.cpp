#include "yv/configuration/enums.hpp"

#include <stdexcept>

namespace yv::configuration {

// ============================================================
// IndexStrategy / KeyringProviderType
// ============================================================

std::string_view index_strategy_to_string(IndexStrategy strategy) noexcept {
    switch (strategy) {
        case IndexStrategy::FirstIndex:       return "first-index";
        case IndexStrategy::UnsafeFirstMatch: return "unsafe-first-match";
        case IndexStrategy::UnsafeBestMatch:  return "unsafe-best-match";
    }
    return "first-index";
}

std::optional<IndexStrategy> parse_index_strategy(std::string_view s) noexcept {
    if (s == "first-index") return IndexStrategy::FirstIndex;
    if (s == "unsafe-first-match") return IndexStrategy::UnsafeFirstMatch;
    if (s == "unsafe-best-match") return IndexStrategy::UnsafeBestMatch;
    return std::nullopt;
}

std::string_view keyring_provider_to_string(KeyringProviderType type) noexcept {
    switch (type) {
        case KeyringProviderType::Disabled:   return "disabled";
        case KeyringProviderType::Subprocess: return "subprocess";
        case KeyringProviderType::Auto:       return "auto";
    }
    return "disabled";
}

std::optional<KeyringProviderType> parse_keyring_provider(std::string_view s) noexcept {
    if (s == "disabled") return KeyringProviderType::Disabled;
    if (s == "subprocess") return KeyringProviderType::Subprocess;
    if (s == "auto") return KeyringProviderType::Auto;
    return std::nullopt;
}

// ============================================================
// DevMode / EditableMode / ExportFormat / ForkStrategy
// ============================================================

std::optional<DevMode> dev_mode_from_args(bool dev, bool no_dev, bool only_dev) noexcept {
    if (only_dev) return DevMode::Only;
    if (dev) return DevMode::Include;
    if (no_dev) return DevMode::Exclude;
    return std::nullopt;
}

std::string_view dev_mode_as_flag(DevMode mode) noexcept {
    switch (mode) {
        case DevMode::Include: return "--dev";
        case DevMode::Only:    return "--only-dev";
        case DevMode::Exclude: return "--no-dev";
    }
    return "--dev";
}

std::string_view editable_keyword(EditableMode mode) noexcept {
    return mode == EditableMode::Editable ? "editable" : "non-editable";
}

std::string_view export_format_to_string(ExportFormat format) noexcept {
    switch (format) {
        case ExportFormat::RequirementsTxt: return "requirements.txt";
        case ExportFormat::Pylock:          return "pylock.toml";
        case ExportFormat::CycloneDx15:     return "cyclonedx1.5";
    }
    return "requirements.txt";
}

std::optional<ExportFormat> parse_export_format(std::string_view s) noexcept {
    if (s == "requirements.txt" || s == "requirements-txt") return ExportFormat::RequirementsTxt;
    if (s == "pylock.toml" || s == "pylock-toml" || s == "pylock") return ExportFormat::Pylock;
    if (s == "cyclonedx1.5" || s == "cyclonedx1.5-json" || s == "cyclonedx") {
        return ExportFormat::CycloneDx15;
    }
    return std::nullopt;
}

std::string_view fork_strategy_to_string(ForkStrategy strategy) noexcept {
    switch (strategy) {
        case ForkStrategy::Fewest:         return "fewest";
        case ForkStrategy::RequiresPython: return "requires-python";
    }
    return "fewest";
}

std::optional<ForkStrategy> parse_fork_strategy(std::string_view s) noexcept {
    if (s == "fewest") return ForkStrategy::Fewest;
    if (s == "requires-python") return ForkStrategy::RequiresPython;
    return std::nullopt;
}

// ============================================================
// ResolutionMode / PrereleaseMode / HashCheckingMode
// ============================================================

std::string_view resolution_mode_to_string(ResolutionMode mode) noexcept {
    switch (mode) {
        case ResolutionMode::Highest:      return "highest";
        case ResolutionMode::Lowest:       return "lowest";
        case ResolutionMode::LowestDirect: return "lowest-direct";
    }
    return "highest";
}

std::optional<ResolutionMode> parse_resolution_mode(std::string_view s) noexcept {
    if (s == "highest") return ResolutionMode::Highest;
    if (s == "lowest") return ResolutionMode::Lowest;
    if (s == "lowest-direct") return ResolutionMode::LowestDirect;
    return std::nullopt;
}

std::string_view prerelease_mode_to_string(PrereleaseMode mode) noexcept {
    switch (mode) {
        case PrereleaseMode::Disallow:             return "disallow";
        case PrereleaseMode::Allow:                return "allow";
        case PrereleaseMode::IfNecessary:          return "if-necessary";
        case PrereleaseMode::Explicit:             return "explicit";
        case PrereleaseMode::IfNecessaryOrExplicit: return "if-necessary-or-explicit";
    }
    return "if-necessary";
}

std::optional<PrereleaseMode> parse_prerelease_mode(std::string_view s) noexcept {
    if (s == "disallow") return PrereleaseMode::Disallow;
    if (s == "allow") return PrereleaseMode::Allow;
    if (s == "if-necessary") return PrereleaseMode::IfNecessary;
    if (s == "explicit") return PrereleaseMode::Explicit;
    if (s == "if-necessary-or-explicit") return PrereleaseMode::IfNecessaryOrExplicit;
    return std::nullopt;
}

bool prerelease_mode_allows_prereleases(PrereleaseMode mode) noexcept {
    return mode == PrereleaseMode::Allow ||
           mode == PrereleaseMode::IfNecessary ||
           mode == PrereleaseMode::IfNecessaryOrExplicit;
}

bool prerelease_mode_requires_prereleases(PrereleaseMode mode) noexcept {
    return mode == PrereleaseMode::Allow;
}

std::optional<HashCheckingMode> hash_checking_mode_from_args(
    std::optional<bool> require_hashes,
    std::optional<bool> verify_hashes) noexcept {
    if (require_hashes == true && verify_hashes == true) {
        throw std::invalid_argument(
            "`--require-hashes` and `--verify-hashes` are mutually exclusive");
    }
    if (require_hashes == true) return HashCheckingMode::Require;
    if (verify_hashes == true) return HashCheckingMode::Verify;
    return std::nullopt;
}

std::optional<HashCheckingMode> hash_checking_mode_from_requirements_txt(
    std::optional<HashCheckingMode> mode,
    bool require_hashes) noexcept {
    if (require_hashes) return HashCheckingMode::Require;
    return mode;
}

bool hash_checking_is_require(HashCheckingMode mode) noexcept {
    return mode == HashCheckingMode::Require || mode == HashCheckingMode::Required;
}

// ============================================================
// ProjectBuildBackend / TrustedPublishing
// ============================================================

std::string_view project_build_backend_to_string(ProjectBuildBackend backend) noexcept {
    switch (backend) {
        case ProjectBuildBackend::Uv:         return "uv";
        case ProjectBuildBackend::Hatch:      return "hatch";
        case ProjectBuildBackend::Flit:       return "flit";
        case ProjectBuildBackend::PDM:        return "pdm";
        case ProjectBuildBackend::Poetry:     return "poetry";
        case ProjectBuildBackend::Setuptools: return "setuptools";
        case ProjectBuildBackend::Maturin:    return "maturin";
        case ProjectBuildBackend::Scikit:     return "scikit";
    }
    return "uv";
}

std::optional<ProjectBuildBackend> parse_project_build_backend(std::string_view s) noexcept {
    if (s == "uv" || s == "yv") return ProjectBuildBackend::Uv;
    if (s == "hatch" || s == "hatchling") return ProjectBuildBackend::Hatch;
    if (s == "flit") return ProjectBuildBackend::Flit;
    if (s == "pdm") return ProjectBuildBackend::PDM;
    if (s == "poetry") return ProjectBuildBackend::Poetry;
    if (s == "setuptools") return ProjectBuildBackend::Setuptools;
    if (s == "maturin") return ProjectBuildBackend::Maturin;
    if (s == "scikit") return ProjectBuildBackend::Scikit;
    return std::nullopt;
}

std::string_view trusted_publishing_to_string(TrustedPublishing mode) noexcept {
    switch (mode) {
        case TrustedPublishing::Automatic: return "automatic";
        case TrustedPublishing::Always:    return "always";
        case TrustedPublishing::Never:     return "never";
    }
    return "automatic";
}

std::optional<TrustedPublishing> parse_trusted_publishing(std::string_view s) noexcept {
    if (s == "automatic") return TrustedPublishing::Automatic;
    if (s == "always") return TrustedPublishing::Always;
    if (s == "never") return TrustedPublishing::Never;
    return std::nullopt;
}

// ============================================================
// LowerBound / RequiredVersion
// ============================================================

std::string_view lower_bound_to_string(LowerBound bound) noexcept {
    switch (bound) {
        case LowerBound::Lower: return "lower";
        case LowerBound::Major: return "major";
        case LowerBound::Minor: return "minor";
        case LowerBound::Exact: return "exact";
    }
    return "lower";
}

yv::VersionSpecifiers lower_bound_specifiers(LowerBound bound, const yv::Version& version) {
    switch (bound) {
        case LowerBound::Lower:
            return yv::VersionSpecifiers(
                {yv::VersionSpecifier::greater_than_equal_version(version)});
        case LowerBound::Exact:
            return yv::VersionSpecifiers(
                {yv::VersionSpecifier::equals_version(version)});
        case LowerBound::Major: {
            const auto& rel = version.release();
            std::size_t leading_zeros = 0;
            while (leading_zeros < rel.size() && rel[leading_zeros] == 0) ++leading_zeros;
            std::vector<std::uint64_t> upper;
            if (leading_zeros == rel.size()) {
                upper.push_back(0);
                upper.push_back(1);
                for (std::size_t i = 2; i < rel.size(); ++i) upper.push_back(0);
            } else {
                const std::uint64_t major = leading_zeros < rel.size() ? rel[leading_zeros] : 0;
                const std::size_t trailing = rel.size() - (leading_zeros + 1);
                for (std::size_t i = 0; i < leading_zeros; ++i) upper.push_back(0);
                upper.push_back(major + 1);
                for (std::size_t i = 0; i < trailing; ++i) upper.push_back(0);
            }
            return yv::VersionSpecifiers({
                yv::VersionSpecifier::greater_than_equal_version(version),
                yv::VersionSpecifier::less_than_version(yv::Version(upper)),
            });
        }
        case LowerBound::Minor: {
            const auto& rel = version.release();
            std::size_t leading_zeros = 0;
            while (leading_zeros < rel.size() && rel[leading_zeros] == 0) ++leading_zeros;
            std::vector<std::uint64_t> upper;
            if (leading_zeros == rel.size()) {
                upper = {0, 0, 1};
                for (std::size_t i = 3; i < rel.size(); ++i) upper.push_back(0);
            } else if (leading_zeros >= 2) {
                const std::uint64_t ms = rel[leading_zeros];
                const std::size_t trailing = rel.size() - (leading_zeros + 1);
                for (std::size_t i = 0; i < leading_zeros; ++i) upper.push_back(0);
                upper.push_back(ms + 1);
                for (std::size_t i = 0; i < trailing; ++i) upper.push_back(0);
            } else {
                const std::size_t idx = leading_zeros + 1;
                const std::uint64_t minor_val = idx < rel.size() ? rel[idx] : 0;
                const std::size_t trailing = rel.size() > idx + 1 ? rel.size() - (idx + 1) : 0;
                for (std::size_t i = 0; i < idx; ++i) {
                    upper.push_back(i < rel.size() ? rel[i] : 0);
                }
                upper.push_back(minor_val + 1);
                for (std::size_t i = 0; i < trailing; ++i) upper.push_back(0);
            }
            return yv::VersionSpecifiers({
                yv::VersionSpecifier::greater_than_equal_version(version),
                yv::VersionSpecifier::less_than_version(yv::Version(upper)),
            });
        }
    }
    return yv::VersionSpecifiers({yv::VersionSpecifier::greater_than_equal_version(version)});
}

RequiredVersion::RequiredVersion(std::string s) : spec(std::move(s)) {
    // Совместимость: одиночная версия `0.5.0` трактуется как `==0.5.0`.
    if (auto ver = yv::Version::try_parse(spec)) {
        specifiers = yv::VersionSpecifiers({yv::VersionSpecifier::equals_version(*ver)});
    } else {
        specifiers = yv::VersionSpecifiers::parse(spec);
    }
}

RequiredVersion parse_required_version(std::string_view s) {
    return RequiredVersion(std::string(s));
}

bool RequiredVersion::contains(const yv::Version& version) const {
    return specifiers.contains(version);
}

} // namespace yv::configuration
