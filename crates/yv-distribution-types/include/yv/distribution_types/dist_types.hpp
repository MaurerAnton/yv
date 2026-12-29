#pragma once

// yv-distribution-types: BuiltDist и SourceDist — конкретные виды дистрибутивов
// (порт uv-distribution-types::{built_dist, source_dist}).

#include "yv/cache_info.hpp"
#include "yv/distribution_filename.hpp"
#include "yv/distribution_types/file.hpp"
#include "yv/distribution_types/id.hpp"
#include "yv/distribution_types/index.hpp"
#include "yv/git_types.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/redacted.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::dist {

// ============================================================
// SourceDistExtension — расширение архива исходного дистрибутива
// ============================================================

enum class SourceDistExtension : std::uint8_t {
    Zip,
    TarGz,
    TarBz2,
    TarXz,
    TarZst,
    Tar,
};

inline std::string_view source_dist_extension_str(SourceDistExtension ext) noexcept {
    switch (ext) {
        case SourceDistExtension::Zip:    return ".zip";
        case SourceDistExtension::TarGz:  return ".tar.gz";
        case SourceDistExtension::TarBz2: return ".tar.bz2";
        case SourceDistExtension::TarXz:  return ".tar.xz";
        case SourceDistExtension::TarZst: return ".tar.zst";
        case SourceDistExtension::Tar:    return ".tar";
    }
    return ".tar.gz";
}

/// Определить расширение sdist по имени файла/URL.
std::optional<SourceDistExtension> parse_source_dist_extension(std::string_view filename);

/// Мост к yv::filename::SourceDistExtension.
inline yv::filename::SourceDistExtension to_filename_ext(SourceDistExtension ext) {
    using F = yv::filename::SourceDistExtension;
    switch (ext) {
        case SourceDistExtension::Zip:    return F::Zip;
        case SourceDistExtension::TarGz:  return F::TarGz;
        case SourceDistExtension::TarBz2: return F::TarBz2;
        case SourceDistExtension::TarXz:  return F::TarXz;
        case SourceDistExtension::TarZst: return F::TarZst;
        case SourceDistExtension::Tar:    return F::Tar;
    }
    return F::TarGz;
}

inline SourceDistExtension from_filename_ext(yv::filename::SourceDistExtension ext) {
    using F = yv::filename::SourceDistExtension;
    switch (ext) {
        case F::Zip:    return SourceDistExtension::Zip;
        case F::TarGz:  return SourceDistExtension::TarGz;
        case F::TarBz2: return SourceDistExtension::TarBz2;
        case F::TarXz:  return SourceDistExtension::TarXz;
        case F::TarZst: return SourceDistExtension::TarZst;
        case F::Tar:    return SourceDistExtension::Tar;
    }
    return SourceDistExtension::TarGz;
}

// ============================================================
// BuiltDist — собранный дистрибутив (wheel)
// ============================================================

struct RegistryBuiltWheel {
    std::string filename;       // e.g., "numpy-1.26.0-cp310-cp310-manylinux_x86_64.whl"
    std::shared_ptr<File> file;
    IndexUrl index;
    std::optional<yv::filename::WheelFilename> parsed_filename;
    std::optional<yv::Version> version;

    const yv::filename::WheelFilename* parsed() const noexcept {
        return parsed_filename.has_value() ? &*parsed_filename : nullptr;
    }

    yv::DisplaySafeUrl url() const;
    std::string cache_key() const;
    std::string to_string() const;
    bool operator==(const RegistryBuiltWheel&) const = default;
};

struct RegistrySourceDist;

struct RegistryBuiltDist {
    std::vector<RegistryBuiltWheel> wheels;
    std::size_t best_wheel_index{0};
    std::optional<std::shared_ptr<RegistrySourceDist>> sdist;

    const RegistryBuiltWheel& best_wheel() const { return wheels[best_wheel_index]; }
    std::size_t wheel_count() const noexcept { return wheels.size(); }
    bool has_sdist() const noexcept { return sdist.has_value(); }
    std::string cache_key() const {
        return (!wheels.empty() && best_wheel_index < wheels.size())
            ? wheels[best_wheel_index].cache_key()
            : std::string{};
    }
    bool operator==(const RegistryBuiltDist&) const = default;
};

struct DirectUrlBuiltDist {
    std::string filename;
    std::string url;
    std::string location;
    std::optional<yv::filename::WheelFilename> parsed_filename;

    const yv::filename::WheelFilename* parsed() const noexcept {
        return parsed_filename.has_value() ? &*parsed_filename : nullptr;
    }

    yv::DisplaySafeUrl display_url() const;
    std::string cache_key() const;
    std::string to_string() const;
    bool operator==(const DirectUrlBuiltDist&) const = default;
};

struct PathBuiltDist {
    std::string filename;
    std::string install_path;
    std::string url;
    std::optional<yv::filename::WheelFilename> parsed_filename;

    const yv::filename::WheelFilename* parsed() const noexcept {
        return parsed_filename.has_value() ? &*parsed_filename : nullptr;
    }

    yv::DisplaySafeUrl display_url() const;
    std::string cache_key() const;
    std::string to_string() const;
    bool operator==(const PathBuiltDist&) const = default;
};

struct GitPathBuiltDist {
    std::string filename;
    std::string git_url;
    std::string install_path;
    std::string url;
    std::optional<yv::filename::WheelFilename> parsed_filename;

    const yv::filename::WheelFilename* parsed() const noexcept {
        return parsed_filename.has_value() ? &*parsed_filename : nullptr;
    }

    yv::DisplaySafeUrl display_url() const;
    std::string cache_key() const;
    std::string to_string() const;
    bool operator==(const GitPathBuiltDist&) const = default;
};

class BuiltDist {
public:
    using Inner = std::variant<
        RegistryBuiltDist,
        DirectUrlBuiltDist,
        PathBuiltDist,
        GitPathBuiltDist>;

    BuiltDist() = default;

    static BuiltDist registry(std::vector<RegistryBuiltWheel> wheels,
                              std::optional<std::shared_ptr<RegistrySourceDist>> sdist = {});
    static BuiltDist direct_url(std::string filename, std::string url, std::string location);
    static BuiltDist path(std::string filename, std::string install_path, std::string url);
    static BuiltDist git_path(std::string filename, std::string git_url,
                              std::string install_path, std::string url);

    const Inner& inner() const noexcept { return inner_; }
    Inner& inner() noexcept { return inner_; }

    bool is_registry() const noexcept { return std::holds_alternative<RegistryBuiltDist>(inner_); }
    bool is_direct_url() const noexcept { return std::holds_alternative<DirectUrlBuiltDist>(inner_); }
    bool is_path() const noexcept { return std::holds_alternative<PathBuiltDist>(inner_); }
    bool is_git_path() const noexcept { return std::holds_alternative<GitPathBuiltDist>(inner_); }
    bool is_local() const noexcept { return is_path() || is_git_path(); }

    const RegistryBuiltDist& as_registry() const { return std::get<RegistryBuiltDist>(inner_); }
    const DirectUrlBuiltDist& as_direct_url() const { return std::get<DirectUrlBuiltDist>(inner_); }
    const PathBuiltDist& as_path() const { return std::get<PathBuiltDist>(inner_); }
    const GitPathBuiltDist& as_git_path() const { return std::get<GitPathBuiltDist>(inner_); }

    std::string filename() const;
    std::optional<yv::filename::WheelFilename> parsed_filename() const;
    std::optional<yv::Version> version() const;
    yv::DisplaySafeUrl url() const;
    std::optional<IndexUrl> index() const;
    std::string cache_key() const;
    DistributionId distribution_id(const std::string& package_name) const;

    bool operator==(const BuiltDist&) const = default;

private:
    Inner inner_;
};

// ============================================================
// SourceDist — исходный дистрибутив (sdist / URL / git / каталог)
// ============================================================

struct RegistrySourceDist {
    std::string name;
    std::string version;
    std::shared_ptr<File> file;
    SourceDistExtension ext{SourceDistExtension::TarGz};
    IndexUrl index;
    std::vector<RegistryBuiltWheel> wheels;
    std::optional<yv::VersionSpecifiers> requires_python;
    std::optional<yv::cache_info::CacheInfo> cache_info;

    yv::DisplaySafeUrl url() const;
    std::string cache_key() const;
    std::optional<yv::Version> parsed_version() const;
    std::string to_string() const;
    bool operator==(const RegistrySourceDist&) const = default;
};

struct DirectUrlSourceDist {
    std::string name;
    std::string location;
    std::optional<std::string> subdirectory;
    SourceDistExtension ext{SourceDistExtension::TarGz};
    std::string url;
    std::optional<yv::Version> version;
    std::optional<yv::VersionSpecifiers> requires_python;
    std::optional<yv::cache_info::CacheInfo> cache_info;

    yv::DisplaySafeUrl display_url() const;
    std::string cache_key() const;
    std::string to_string() const;
    bool operator==(const DirectUrlSourceDist&) const = default;
};

struct PathSourceDist {
    std::string name;
    std::optional<std::string> version;
    std::string install_path;
    SourceDistExtension ext{SourceDistExtension::TarGz};
    std::string url;
    std::optional<yv::VersionSpecifiers> requires_python;
    std::optional<yv::cache_info::CacheInfo> cache_info;

    std::string cache_key() const { return !url.empty() ? url : install_path; }
    std::string to_string() const;
    bool operator==(const PathSourceDist&) const = default;
};

struct DirectorySourceDist {
    std::string name;
    std::string install_path;
    std::optional<bool> editable;
    std::optional<bool> is_virtual;
    std::string url;
    std::optional<std::string> subdirectory;
    std::optional<yv::Version> version;
    std::optional<yv::VersionSpecifiers> requires_python;
    std::optional<yv::cache_info::CacheInfo> cache_info;

    bool is_editable() const noexcept { return editable.value_or(false); }
    bool is_virtual_pkg() const noexcept { return is_virtual.value_or(false); }
    std::string cache_key() const;
    std::string to_string() const;
    bool operator==(const DirectorySourceDist&) const = default;
};

struct GitPathSourceDist {
    std::string name;
    std::string git_url;
    std::string install_path;
    SourceDistExtension ext{SourceDistExtension::TarGz};
    std::string url;
    std::optional<yv::git::GitUrl> parsed_git_url;
    std::optional<yv::Version> version;
    std::optional<yv::VersionSpecifiers> requires_python;
    std::optional<yv::cache_info::CacheInfo> cache_info;

    std::string cache_key() const;
    std::string to_string() const;
    bool operator==(const GitPathSourceDist&) const = default;
};

struct GitDirectorySourceDist {
    std::string name;
    std::string git_url;
    std::optional<std::string> subdirectory;
    std::string url;
    std::optional<bool> editable;
    std::optional<yv::git::GitUrl> parsed_git_url;
    std::optional<yv::Version> version;
    std::optional<yv::VersionSpecifiers> requires_python;
    std::optional<yv::cache_info::CacheInfo> cache_info;

    bool is_editable() const noexcept { return editable.value_or(false); }
    std::string cache_key() const;
    std::string to_string() const;
    bool operator==(const GitDirectorySourceDist&) const = default;
};

class SourceDist {
public:
    using Inner = std::variant<
        RegistrySourceDist,
        DirectUrlSourceDist,
        PathSourceDist,
        DirectorySourceDist,
        GitPathSourceDist,
        GitDirectorySourceDist>;

    SourceDist() = default;

    const Inner& inner() const noexcept { return inner_; }
    Inner& inner() noexcept { return inner_; }

    bool is_registry() const noexcept { return std::holds_alternative<RegistrySourceDist>(inner_); }
    bool is_direct_url() const noexcept { return std::holds_alternative<DirectUrlSourceDist>(inner_); }
    bool is_path() const noexcept { return std::holds_alternative<PathSourceDist>(inner_); }
    bool is_directory() const noexcept { return std::holds_alternative<DirectorySourceDist>(inner_); }
    bool is_git() const noexcept {
        return std::holds_alternative<GitPathSourceDist>(inner_) ||
               std::holds_alternative<GitDirectorySourceDist>(inner_);
    }
    bool is_git_directory() const noexcept {
        return std::holds_alternative<GitDirectorySourceDist>(inner_);
    }

    bool is_editable() const;
    bool is_local() const;
    std::optional<std::string> name() const;
    std::optional<yv::Version> version() const;
    std::optional<SourceDistExtension> extension() const;
    std::optional<std::string> subdirectory() const;
    std::optional<IndexUrl> index() const;
    std::string cache_key() const;
    DistributionId distribution_id() const;

    bool operator==(const SourceDist&) const = default;

private:
    Inner inner_;
};

} // namespace yv::dist
