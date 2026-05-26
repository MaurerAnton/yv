#pragma once
// yv-distribution-types: Core distribution type system
// C++20 translation of uv-distribution-types (12,337 Rust lines)
// Defines: Dist, BuiltDist, SourceDist, Requirement, IndexUrl, File, Resolution, etc.

#include <algorithm>
#include <chrono>
#include <compare>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/small_string.hpp"
#include "yv/fastid.hpp"
#include "yv/redacted.hpp"

namespace yv::dist {

// ============================================================
// Forward declarations
// ============================================================
class Dist;
class File;
class IndexUrl;
class PackageId;
class Resolution;
class Requirement;
class RequiresPython;
struct BuildInfo;
struct RegistryBuiltWheel;
struct RegistryBuiltDist;
struct DirectUrlBuiltDist;
struct PathBuiltDist;
struct RegistrySourceDist;
struct DirectUrlSourceDist;
struct PathSourceDist;
struct DirectorySourceDist;
struct GitPathBuiltDist;
struct GitPathSourceDist;
struct GitDirectorySourceDist;

// ============================================================
// File — Distribution file metadata
// ============================================================
class File {
public:
    File() = default;
    File(std::string filename, uint64_t size, std::string sha256,
         std::chrono::system_clock::time_point upload_time = {});

    const std::string& filename() const { return filename_; }
    uint64_t size() const { return size_; }
    const std::string& sha256() const { return sha256_; }
    std::chrono::system_clock::time_point upload_time() const { return upload_time_; }

    auto operator<=>(const File&) const = default;
    bool operator==(const File&) const = default;

    std::string to_string() const;

private:
    std::string filename_;
    uint64_t size_{0};
    std::string sha256_;
    std::chrono::system_clock::time_point upload_time_;
};

// ============================================================
// Source distribution extension
// ============================================================
enum class SourceDistExtension : uint8_t {
    Zip,
    TarGz,
    TarBz2,
    TarXz,
    TarZst,
    Tar,
};

inline std::string_view source_dist_extension_str(SourceDistExtension ext) {
    switch (ext) {
        case SourceDistExtension::Zip:   return ".zip";
        case SourceDistExtension::TarGz: return ".tar.gz";
        case SourceDistExtension::TarBz2: return ".tar.bz2";
        case SourceDistExtension::TarXz: return ".tar.xz";
        case SourceDistExtension::TarZst: return ".tar.zst";
        case SourceDistExtension::Tar:   return ".tar";
    }
    return "?";
}

// ============================================================
// BuildInfo — Build metadata for a package
// ============================================================
struct BuildInfo {
    std::string backend;                // "hatchling", "setuptools", etc.
    std::vector<std::string> requires_dist;  // build dependencies
};

// ============================================================
// IndexUrl — Package index URL
// ============================================================
class IndexUrl {
public:
    enum class Scheme : uint8_t { Https, Http, File };

    IndexUrl() = default;
    IndexUrl(std::string url, Scheme scheme = Scheme::Https);

    const std::string& url() const { return url_; }
    Scheme scheme() const { return scheme_; }
    bool is_file() const { return scheme_ == Scheme::File; }
    bool is_default_pypi() const;

    auto operator<=>(const IndexUrl&) const = default;
    bool operator==(const IndexUrl&) const = default;

    static IndexUrl pypi();
    static IndexUrl parse(std::string_view s);

    std::string to_string() const;

private:
    std::string url_;
    Scheme scheme_{Scheme::Https};
};

// ============================================================
// RegistryBuiltWheel — A wheel from a registry
// ============================================================
struct RegistryBuiltWheel {
    std::string filename;       // e.g., "numpy-1.26.0-cp310-cp310-manylinux_x86_64.whl"
    std::shared_ptr<File> file;
    IndexUrl index;

    std::string to_string() const;
    bool operator==(const RegistryBuiltWheel&) const = default;
};

// ============================================================
// RegistryBuiltDist — A built distribution from a registry
// ============================================================
struct RegistryBuiltDist {
    std::vector<RegistryBuiltWheel> wheels;
    size_t best_wheel_index{0};
    std::optional<std::shared_ptr<class RegistrySourceDist>> sdist;

    const RegistryBuiltWheel& best_wheel() const { return wheels[best_wheel_index]; }
    bool has_sdist() const { return sdist.has_value(); }
};

// ============================================================
// DirectUrlBuiltDist — A built dist from a URL
// ============================================================
struct DirectUrlBuiltDist {
    std::string filename;
    std::string url;
    std::string location;

    std::string to_string() const;
    bool operator==(const DirectUrlBuiltDist&) const = default;
};

// ============================================================
// PathBuiltDist — A built dist from a local path
// ============================================================
struct PathBuiltDist {
    std::string filename;
    std::string install_path;
    std::string url;

    bool operator==(const PathBuiltDist&) const = default;
};
// ============================================================
// GitPathBuiltDist
// ============================================================
struct GitPathBuiltDist {
    std::string filename;
    std::string git_url;
    std::string install_path;
    std::string url;

    bool operator==(const GitPathBuiltDist&) const = default;
};


// ============================================================
// BuiltDist — Any type of built (wheel) distribution
// ============================================================
class BuiltDist {
public:
    using Inner = std::variant<
        RegistryBuiltDist,
        DirectUrlBuiltDist,
        PathBuiltDist,
        GitPathBuiltDist
    >;

    BuiltDist() = default;

    static BuiltDist registry(std::vector<RegistryBuiltWheel> wheels,
                              std::optional<std::shared_ptr<RegistrySourceDist>> sdist = {});
    static BuiltDist direct_url(std::string filename, std::string url, std::string location);
    static BuiltDist path(std::string filename, std::string install_path, std::string url);
    static BuiltDist git_path(std::string filename, std::string git_url, std::string install_path, std::string url);

    const Inner& inner() const { return inner_; }
    Inner& inner() { return inner_; }

    bool is_registry() const { return std::holds_alternative<RegistryBuiltDist>(inner_); }
    bool is_direct_url() const { return std::holds_alternative<DirectUrlBuiltDist>(inner_); }
    bool is_path() const { return std::holds_alternative<PathBuiltDist>(inner_); }

    const RegistryBuiltDist& as_registry() const { return std::get<RegistryBuiltDist>(inner_); }
    const DirectUrlBuiltDist& as_direct_url() const { return std::get<DirectUrlBuiltDist>(inner_); }
    const PathBuiltDist& as_path() const { return std::get<PathBuiltDist>(inner_); }

    bool operator==(const BuiltDist&) const = default;

private:
    Inner inner_;
};

// ============================================================
// RegistrySourceDist — A source dist from a registry
// ============================================================
struct RegistrySourceDist {
    std::string name;
    std::string version;       // PEP 440 version string
    std::shared_ptr<File> file;
    SourceDistExtension ext{SourceDistExtension::TarGz};
    IndexUrl index;
    std::vector<RegistryBuiltWheel> wheels;

    std::string to_string() const;
};

// ============================================================
// DirectUrlSourceDist
// ============================================================
struct DirectUrlSourceDist {
    std::string name;
    std::string location;
    std::optional<std::string> subdirectory;
    SourceDistExtension ext{SourceDistExtension::TarGz};
    std::string url;

    std::string to_string() const;
};

// ============================================================
// PathSourceDist — Source dist from a local path
// ============================================================
struct PathSourceDist {
    std::string name;
    std::optional<std::string> version;
    std::string install_path;
    SourceDistExtension ext{SourceDistExtension::TarGz};
    std::string url;

    std::string to_string() const;
};

// ============================================================
// DirectorySourceDist — An editable or virtual directory project
// ============================================================
struct DirectorySourceDist {
    std::string name;
    std::string install_path;
    std::optional<bool> editable;
    std::optional<bool> is_virtual;
    std::string url;

    bool is_editable() const { return editable.value_or(false); }
    bool is_virtual_pkg() const { return is_virtual.value_or(false); }

    std::string to_string() const;
};

// ============================================================
// GitPathSourceDist
// ============================================================
struct GitPathSourceDist {
    std::string name;
    std::string git_url;
    std::string install_path;
    SourceDistExtension ext{SourceDistExtension::TarGz};
    std::string url;

    bool operator==(const GitPathSourceDist&) const = default;
};

// ============================================================
// GitDirectorySourceDist
// ============================================================
struct GitDirectorySourceDist {
    std::string name;
    std::string git_url;
    std::optional<std::string> subdirectory;
    std::string url;

    bool operator==(const GitDirectorySourceDist&) const = default;
};

// ============================================================
// SourceDist — Any type of source distribution
// ============================================================
class SourceDist {
public:
    using Inner = std::variant<
        RegistrySourceDist,
        DirectUrlSourceDist,
        PathSourceDist,
        DirectorySourceDist,
        GitPathSourceDist,
        GitDirectorySourceDist
    >;

    SourceDist() = default;

    const Inner& inner() const { return inner_; }
    Inner& inner() { return inner_; }

    bool is_registry() const { return std::holds_alternative<RegistrySourceDist>(inner_); }
    bool is_direct_url() const { return std::holds_alternative<DirectUrlSourceDist>(inner_); }
    bool is_path() const { return std::holds_alternative<PathSourceDist>(inner_); }
    bool is_directory() const { return std::holds_alternative<DirectorySourceDist>(inner_); }
    bool is_git() const {
        return std::holds_alternative<GitPathSourceDist>(inner_) ||
               std::holds_alternative<GitDirectorySourceDist>(inner_);
    }

    bool is_editable() const;
    bool is_local() const;
    std::optional<std::string> name() const;
    std::optional<std::string> version() const;
    std::optional<SourceDistExtension> extension() const;

    bool operator==(const SourceDist&) const = default;

private:
    Inner inner_;
};

// ============================================================
// Dist — The main distribution type (built or source)
// ============================================================
class Dist {
public:
    using Inner = std::variant<BuiltDist, SourceDist>;

    Dist() : inner_(BuiltDist()) {}
    explicit Dist(BuiltDist b) : inner_(std::move(b)) {}
    explicit Dist(SourceDist s) : inner_(std::move(s)) {}

    bool is_built() const { return std::holds_alternative<BuiltDist>(inner_); }
    bool is_source() const { return std::holds_alternative<SourceDist>(inner_); }

    BuiltDist& as_built() { return std::get<BuiltDist>(inner_); }
    const BuiltDist& as_built() const { return std::get<BuiltDist>(inner_); }
    SourceDist& as_source() { return std::get<SourceDist>(inner_); }
    const SourceDist& as_source() const { return std::get<SourceDist>(inner_); }

    bool is_local() const;
    bool is_editable() const;

    bool operator==(const Dist&) const = default;

private:
    Inner inner_;
};

// ============================================================
// PackageId — Unique identifier for a package version
// ============================================================
class PackageId {
public:
    PackageId() = default;
    PackageId(std::string name, std::string version);

    const std::string& name() const { return name_; }
    const std::string& version() const { return version_; }

    auto operator<=>(const PackageId&) const = default;
    bool operator==(const PackageId&) const = default;

    std::string to_string() const;

    struct Hash {
        size_t operator()(const PackageId& id) const {
            return std::hash<std::string>{}(id.name_) ^
                   (std::hash<std::string>{}(id.version_) << 1);
        }
    };

private:
    std::string name_;
    std::string version_;
};

// ============================================================
// Resolution — Resolved package graph
// ============================================================
class Resolution {
public:
    Resolution() = default;

    void add_package(PackageId id, Dist dist);
    size_t size() const { return packages_.size(); }
    bool contains(const PackageId& id) const;
    const Dist& get(const PackageId& id) const;

    auto begin() const { return packages_.begin(); }
    auto end() const { return packages_.end(); }

private:
    std::unordered_map<PackageId, Dist, PackageId::Hash> packages_;
};

// ============================================================
// RequiresPython — Python version requirement
// ============================================================
class RequiresPython {
public:
    RequiresPython() = default;
    explicit RequiresPython(std::string spec);

    const std::string& spec() const { return spec_; }
    bool is_satisfied_by(const std::string& python_version) const;

    auto operator<=>(const RequiresPython&) const = default;
    bool operator==(const RequiresPython&) const = default;

private:
    std::string spec_;  // e.g., ">=3.8,<3.13"
};

// ============================================================
// CachedDist — A cached distribution entry
// ============================================================
enum class CachedDistKind : uint8_t {
    Registry,
    DirectUrl,
};

class CachedDist {
public:
    CachedDist() = default;
    CachedDist(std::string path, CachedDistKind kind, std::chrono::system_clock::time_point cached_at);

    const std::string& path() const { return path_; }
    CachedDistKind kind() const { return kind_; }
    std::chrono::system_clock::time_point cached_at() const { return cached_at_; }

    bool is_fresh(std::chrono::seconds max_age = std::chrono::hours(24)) const;

private:
    std::string path_;
    CachedDistKind kind_{CachedDistKind::Registry};
    std::chrono::system_clock::time_point cached_at_;
};

// ============================================================
// Origin — Where a distribution came from
// ============================================================
enum class Origin : uint8_t {
    Registry,
    DirectUrl,
    Local,
    Git,
    Workspace,
};

inline std::string_view origin_str(Origin o) {
    switch (o) {
        case Origin::Registry:   return "registry";
        case Origin::DirectUrl:  return "direct-url";
        case Origin::Local:      return "local";
        case Origin::Git:        return "git";
        case Origin::Workspace:  return "workspace";
    }
    return "?";
}

// ============================================================
// ExcludeNewer — Exclude packages newer than a date
// ============================================================
class ExcludeNewer {
public:
    ExcludeNewer() = default;
    explicit ExcludeNewer(std::chrono::system_clock::time_point cutoff);

    const std::chrono::system_clock::time_point& cutoff() const { return cutoff_; }
    bool is_set() const { return is_set_; }
    bool excludes(std::chrono::system_clock::time_point upload_time) const;

private:
    std::chrono::system_clock::time_point cutoff_;
    bool is_set_{false};
};

// ============================================================
// HashPolicy — How package hashes are handled
// ============================================================
enum class HashPolicy : uint8_t {
    None,       // No hash verification
    Generate,   // Generate and store hashes
    Require,    // Require hashes to be present
    Verify,     // Verify hashes
};

inline std::string_view hash_policy_str(HashPolicy p) {
    switch (p) {
        case HashPolicy::None:     return "none";
        case HashPolicy::Generate: return "generate";
        case HashPolicy::Require:  return "require";
        case HashPolicy::Verify:   return "verify";
    }
    return "?";
}

} // namespace yv::dist
