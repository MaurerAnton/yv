#pragma once
// yv-distribution: Distribution download and build logic
// C++20 translation of uv-distribution from uv

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "yv/distribution_types.hpp"
#include "yv/pep440.hpp"

namespace yv::dist {

// ============================================================
// Distribution database — resolves and caches dist metadata
// ============================================================
class DistributionDatabase {
public:
    DistributionDatabase() = default;

    /// Resolve a package name + version/url to a concrete Dist
    std::optional<Dist> resolve(const std::string& name,
                                const std::optional<std::string>& version_spec);

    /// Fetch metadata for a package from a registry
    std::optional<RegistryBuiltDist> fetch_registry_metadata(
        const std::string& name, const std::string& version, const IndexUrl& index);

    /// Fetch metadata for a direct URL distribution
    std::optional<DirectUrlBuiltDist> fetch_direct_url_metadata(const std::string& url);

    /// Get the best matching wheel for the current platform
    std::optional<RegistryBuiltWheel> select_best_wheel(
        const RegistryBuiltDist& dist, const std::vector<std::string>& platform_tags);

private:
    // Cache for registry metadata lookups
    std::unordered_map<std::string, RegistryBuiltDist> metadata_cache_;
};

// ============================================================
// Distribution downloader
// ============================================================
class DistributionDownloader {
public:
    DistributionDownloader() = default;

    /// Download a distribution to the cache
    std::optional<std::string> download(const Dist& dist, const std::string& cache_dir);

    /// Build a source distribution into a wheel
    std::optional<std::string> build_wheel(const SourceDist& sdist,
                                            const std::string& output_dir,
                                            const BuildInfo& build_info);

    /// Extract a wheel archive
    std::optional<std::string> extract_wheel(const std::string& wheel_path,
                                              const std::string& target_dir);

private:
    std::string cache_dir_;
};

// ============================================================
// Platform tag compatibility
// ============================================================
class PlatformTags {
public:
    PlatformTags() = default;

    /// Get the platform tags for the current system
    static std::vector<std::string> current();

    /// Check if a wheel filename is compatible with given platform tags
    static bool is_compatible(const std::string& wheel_filename,
                              const std::vector<std::string>& tags);

    /// Parse platform tags from a wheel filename
    static std::vector<std::string> parse_from_filename(const std::string& filename);
};

// ============================================================
// Source dist extension resolver
// ============================================================
class SourceDistResolver {
public:
    /// Determine the source dist extension from a filename
    static std::optional<SourceDistExtension> from_filename(const std::string& filename);

    /// Determine the source dist extension from a URL
    static std::optional<SourceDistExtension> from_url(const std::string& url);
};

// ============================================================
// Build context
// ============================================================
class BuildContext {
public:
    BuildContext() = default;

    /// Set up a build environment (create temp dir, set up isolation)
    bool setup(const std::string& source_dir, const std::string& output_dir);

    /// Run the build backend
    bool run_build(const BuildInfo& info);

    /// Clean up build artifacts
    void cleanup();

    const std::string& output_dir() const { return output_dir_; }

private:
    std::string temp_dir_;
    std::string output_dir_;
    std::string source_dir_;
};

// ============================================================
// Distribution error types
// ============================================================
enum class DistErrorKind : uint8_t {
    NotFound,
    NetworkError,
    HashMismatch,
    BuildError,
    UnsupportedPlatform,
    CacheError,
    InvalidMetadata,
};

class DistError : public std::runtime_error {
public:
    DistError(DistErrorKind kind, const std::string& msg)
        : std::runtime_error(msg), kind_(kind) {}

    DistErrorKind kind() const { return kind_; }

private:
    DistErrorKind kind_;
};

} // namespace yv::dist
