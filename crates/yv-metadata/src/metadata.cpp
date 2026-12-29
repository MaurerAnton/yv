#include "yv/metadata.hpp"
#include "archive_reader.hpp"

#include <cctype>
#include <filesystem>

namespace yv::metadata {

// ============================================================
// DistInfoStem
// ============================================================

std::variant<DistInfoStem, MetadataError> DistInfoStem::parse(std::string_view filename) {
    std::string s = detail::basename_of(detail::strip_trailing_slash(filename));
    const std::string suffix = ".dist-info";
    if (!s.ends_with(suffix)) {
        return MetadataError(MetadataError::Kind::InvalidMetadata,
                             "Not a .dist-info stem: " + s,
                             std::string(filename), s);
    }
    std::string stem = s.substr(0, s.size() - suffix.size());
    // Последний дефис разделяет имя пакета и версию.
    auto dash = stem.rfind('-');
    if (dash == std::string::npos || dash == 0 || dash + 1 >= stem.size()) {
        return MetadataError(MetadataError::Kind::InvalidMetadata,
                             "Invalid .dist-info stem: " + s,
                             std::string(filename), s);
    }
    auto name_res = yv::PackageName::try_parse(stem.substr(0, dash));
    if (!name_res.has_value()) {
        return MetadataError(MetadataError::Kind::NameMismatch,
                             "Invalid package name in .dist-info stem: " + s,
                             std::string(filename), s);
    }
    auto ver_res = yv::Version::parse(stem.substr(dash + 1));
    if (auto* ver = std::get_if<yv::Version>(&ver_res)) {
        return DistInfoStem(*name_res, *ver);
    }
    return MetadataError(MetadataError::Kind::VersionMismatch,
                         "Invalid version in .dist-info stem: " + s,
                         std::string(filename), s);
}

std::variant<DistInfoStem, MetadataError> DistInfoStem::parse_with_hint(
    std::string_view filename, const yv::PackageName& hint) {
    std::string s = detail::basename_of(detail::strip_trailing_slash(filename));
    const std::string suffix = ".dist-info";
    if (!s.ends_with(suffix)) {
        return MetadataError(MetadataError::Kind::InvalidMetadata,
                             "Not a .dist-info stem: " + s,
                             std::string(filename), s);
    }
    std::string stem = s.substr(0, s.size() - suffix.size());
    std::string hint_norm = hint.as_str();
    std::string stem_lower = stem;
    for (char& c : stem_lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    std::string prefix = hint_norm + "-";
    if (stem_lower.size() > prefix.size() &&
        stem_lower.compare(0, prefix.size(), prefix) == 0) {
        std::string ver_part = stem.substr(prefix.size());
        auto ver_res = yv::Version::parse(ver_part);
        if (auto* ver = std::get_if<yv::Version>(&ver_res)) {
            return DistInfoStem(hint, *ver);
        }
        return MetadataError(MetadataError::Kind::VersionMismatch,
                             "Invalid version in .dist-info stem: " + s,
                             std::string(filename), s);
    }
    return parse(filename);
}

// ============================================================
// Валидация метаданных
// ============================================================

std::optional<MetadataError> validate_metadata(
    const DistInfoStem& expected,
    const yv::pypi::CoreMetadata& metadata,
    std::string_view filename) {
    // Проверка имени пакета (нормализация PEP 503).
    auto actual_name = yv::PackageName::try_parse(metadata.name);
    if (!actual_name.has_value()) {
        return MetadataError(MetadataError::Kind::NameMismatch,
                             "Missing or invalid Name in METADATA",
                             {}, std::string(filename),
                             expected.name.as_str(), expected.version.to_string(),
                             metadata.name, metadata.version);
    }
    if (actual_name->as_str() != expected.name.as_str()) {
        return MetadataError(MetadataError::Kind::NameMismatch,
                             "Package name mismatch between filename and METADATA: expected " +
                                 expected.name.as_str() + ", found " + metadata.name,
                             {}, std::string(filename),
                             expected.name.as_str(), expected.version.to_string(),
                             metadata.name, metadata.version);
    }

    // Проверка версии пакета (PEP 440).
    auto actual_ver = yv::Version::parse(metadata.version);
    if (auto* av = std::get_if<yv::Version>(&actual_ver)) {
        if (*av != expected.version) {
            return MetadataError(MetadataError::Kind::VersionMismatch,
                                 "Package version mismatch between filename and METADATA: expected " +
                                     expected.version.to_string() + ", found " + metadata.version,
                                 {}, std::string(filename),
                                 expected.name.as_str(), expected.version.to_string(),
                                 metadata.name, metadata.version);
        }
    } else {
        return MetadataError(MetadataError::Kind::VersionMismatch,
                             "Invalid PEP 440 Version in METADATA: " + metadata.version,
                             {}, std::string(filename),
                             expected.name.as_str(), expected.version.to_string(),
                             metadata.name, metadata.version);
    }

    return std::nullopt;
}

// ============================================================
// read_archive_metadata / read_wheel_metadata / read_flat_wheel_metadata
// ============================================================

std::variant<yv::pypi::CoreMetadata, MetadataError> read_archive_metadata(
    std::string_view filename, std::string_view bytes) {
    detail::TempArchiveFile temp(filename, bytes);
    if (!temp.valid()) {
        return MetadataError(MetadataError::Kind::Io,
                             "Failed to create temporary archive file",
                             {}, std::string(filename));
    }
    auto expected = detail::expected_stem_from_filename(filename);
    return detail::read_archive_from_disk(temp.path(), std::string(filename), expected);
}

std::variant<yv::pypi::CoreMetadata, MetadataError> read_wheel_metadata(
    const std::filesystem::path& wheel_path) {
    std::error_code ec;
    if (!std::filesystem::exists(wheel_path, ec)) {
        return MetadataError(MetadataError::Kind::Io,
                             "Wheel file does not exist: " + wheel_path.string(),
                             wheel_path.string(), wheel_path.filename().string());
    }
    std::string fname = wheel_path.filename().string();
    auto expected = detail::expected_stem_from_filename(fname);
    return detail::read_archive_from_disk(wheel_path, fname, expected);
}

std::variant<yv::pypi::CoreMetadata, MetadataError> read_flat_wheel_metadata(
    const std::filesystem::path& dist_info_path) {
    std::filesystem::path dist_info_dir;
    std::filesystem::path meta_path = dist_info_path;
    std::error_code ec;
    if (std::filesystem::is_directory(dist_info_path, ec)) {
        meta_path = dist_info_path / "METADATA";
        dist_info_dir = dist_info_path;
    } else if (dist_info_path.filename() == "METADATA") {
        dist_info_dir = dist_info_path.parent_path();
    } else {
        dist_info_dir = dist_info_path;
    }

    auto content = detail::read_file_bytes(meta_path);
    if (!content.has_value()) {
        return MetadataError(MetadataError::Kind::MissingDistInfo,
                             "METADATA file not found at: " + meta_path.string(),
                             meta_path.string(), dist_info_dir.filename().string());
    }

    yv::pypi::CoreMetadata meta;
    try {
        meta = yv::pypi::CoreMetadata::parse(*content);
    } catch (const std::exception& e) {
        return MetadataError(MetadataError::Kind::InvalidMetadata,
                             std::string("Invalid METADATA: ") + e.what(),
                             meta_path.string(), dist_info_dir.filename().string());
    }

    std::string dir_name = dist_info_dir.filename().string();
    if (dir_name.ends_with(".dist-info")) {
        auto stem_res = DistInfoStem::parse(dir_name);
        if (auto* stem = std::get_if<DistInfoStem>(&stem_res)) {
            if (auto err = validate_metadata(*stem, meta, dir_name); err.has_value()) {
                err->path = meta_path.string();
                return *err;
            }
        }
    }
    return meta;
}

// ============================================================
// Legacy API: PackageMetadata, from_dist_info, from_wheel
// ============================================================

PackageMetadata to_package_metadata(const yv::pypi::CoreMetadata& core) {
    PackageMetadata pm;
    pm.name = core.name;
    pm.version = core.version;
    pm.summary = core.summary;
    pm.author = core.author;
    pm.license = core.license;
    pm.home_page = core.home_page;
    pm.requires_dist = core.requires_dist;
    pm.classifiers = core.classifiers;
    return pm;
}

std::optional<PackageMetadata> from_dist_info(const std::string& path) {
    std::filesystem::path meta = std::filesystem::path(path) / "METADATA";
    std::error_code ec;
    if (!std::filesystem::exists(meta, ec)) {
        meta = std::filesystem::path(path) / "PKG-INFO";
        if (!std::filesystem::exists(meta, ec)) {
            return std::nullopt;
        }
    }
    auto content = detail::read_file_bytes(meta);
    if (!content.has_value()) return std::nullopt;
    return to_package_metadata(yv::pypi::CoreMetadata::parse(*content));
}

std::optional<PackageMetadata> from_wheel(const std::string& wheel_path) {
    auto res = read_wheel_metadata(std::filesystem::path(wheel_path));
    if (auto* core = std::get_if<yv::pypi::CoreMetadata>(&res)) {
        return to_package_metadata(*core);
    }
    return std::nullopt;
}

} // namespace yv::metadata
