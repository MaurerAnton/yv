#include "archive_reader.hpp"

#include <atomic>
#include <chrono>
#include <fstream>
#include <set>
#include <sstream>

namespace yv::metadata::detail {

std::string strip_trailing_slash(std::string_view s) {
    while (!s.empty() && (s.back() == '/' || s.back() == '\\')) {
        s.remove_suffix(1);
    }
    return std::string(s);
}

std::string basename_of(std::string_view s) {
    auto pos = s.find_last_of("/\\");
    if (pos == std::string_view::npos) return std::string(s);
    return std::string(s.substr(pos + 1));
}

std::optional<std::string> read_file_bytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

std::optional<DistInfoStem> expected_stem_from_filename(std::string_view filename) {
    if (filename.ends_with(".whl")) {
        auto parsed = yv::filename::WheelFilename::parse(filename);
        if (auto* wf = std::get_if<yv::filename::WheelFilename>(&parsed)) {
            return DistInfoStem(wf->name, wf->version);
        }
        return std::nullopt;
    }
    if (yv::dist::parse_source_dist_extension(filename).has_value()) {
        auto parsed = yv::filename::SourceDistFilename::parse_normalized_filename(filename);
        if (auto* sf = std::get_if<yv::filename::SourceDistFilename>(&parsed)) {
            return DistInfoStem(sf->name, sf->version);
        }
    }
    return std::nullopt;
}

// ============================================================
// TempArchiveFile
// ============================================================

TempArchiveFile::TempArchiveFile(std::string_view filename, std::string_view bytes) {
    static std::atomic<std::uint64_t> counter{0};
    auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto seq = counter.fetch_add(1, std::memory_order_relaxed);
    std::string clean_name = basename_of(filename);
    if (clean_name.empty()) clean_name = "archive.bin";
    fs_path_ = std::filesystem::temp_directory_path() /
               ("yv-meta-" + std::to_string(stamp) + "-" + std::to_string(seq) +
                "-" + clean_name);
    std::ofstream out(fs_path_, std::ios::binary | std::ios::trunc);
    if (out) {
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        valid_ = static_cast<bool>(out);
    }
}

TempArchiveFile::~TempArchiveFile() {
    if (valid_ && !fs_path_.empty()) {
        std::error_code ec;
        std::filesystem::remove(fs_path_, ec);
    }
}

// ============================================================
// Разбор архива
// ============================================================

std::variant<yv::pypi::CoreMetadata, MetadataError> read_archive_from_disk(
    const std::filesystem::path& archive_path,
    const std::string& filename_str,
    const std::optional<DistInfoStem>& expected_stem) {

    std::vector<yv::extract::ArchiveEntryInfo> entries;
    try {
        entries = yv::extract::list_entries(archive_path);
    } catch (const std::exception& e) {
        return MetadataError(MetadataError::Kind::InvalidMetadata,
                             std::string("Failed to read archive: ") + e.what(),
                             archive_path.string(), filename_str);
    }

    std::set<std::string> dist_info_dirs;
    std::vector<std::string> metadata_members;
    std::vector<std::string> pkg_info_members;

    for (const auto& entry : entries) {
        if (entry.is_dir) continue;
        std::string p = entry.path;
        for (char& c : p) {
            if (c == '\\') c = '/';
        }
        const std::string suffix_meta = "/METADATA";
        if (p.size() > suffix_meta.size() &&
            p.compare(p.size() - suffix_meta.size(), suffix_meta.size(), suffix_meta) == 0) {
            std::string dir_path = p.substr(0, p.size() - suffix_meta.size());
            std::string dir_name = basename_of(dir_path);
            if (dir_name.size() > 10 && dir_name.ends_with(".dist-info")) {
                dist_info_dirs.insert(dir_path);
                metadata_members.push_back(entry.path);
            }
        } else if (p == "PKG-INFO" || p.ends_with("/PKG-INFO")) {
            pkg_info_members.push_back(entry.path);
        }
    }

    if (dist_info_dirs.empty()) {
        // Для sdist допускаем наличие PKG-INFO, если это не wheel.
        bool is_wheel = filename_str.ends_with(".whl");
        if (!is_wheel && !pkg_info_members.empty()) {
            auto content = yv::extract::read_file_from_archive(archive_path, pkg_info_members.front());
            if (!content.has_value()) {
                return MetadataError(MetadataError::Kind::InvalidMetadata,
                                     "Failed to read PKG-INFO from archive",
                                     archive_path.string(), filename_str);
            }
            yv::pypi::CoreMetadata meta;
            try {
                meta = yv::pypi::CoreMetadata::parse(*content);
            } catch (const std::exception& e) {
                return MetadataError(MetadataError::Kind::InvalidMetadata,
                                     std::string("Invalid PKG-INFO: ") + e.what(),
                                     archive_path.string(), filename_str);
            }
            if (expected_stem.has_value()) {
                if (auto err = validate_metadata(*expected_stem, meta, filename_str);
                    err.has_value()) {
                    return *err;
                }
            }
            return meta;
        }
        return MetadataError(MetadataError::Kind::MissingDistInfo,
                             "No .dist-info/METADATA found in archive",
                             archive_path.string(), filename_str);
    }

    if (dist_info_dirs.size() > 1) {
        return MetadataError(MetadataError::Kind::MultipleDistInfo,
                             "Multiple .dist-info directories found in archive",
                             archive_path.string(), filename_str);
    }

    auto content = yv::extract::read_file_from_archive(archive_path, metadata_members.front());
    if (!content.has_value()) {
        return MetadataError(MetadataError::Kind::InvalidMetadata,
                             "Failed to read METADATA from archive",
                             archive_path.string(), filename_str);
    }

    yv::pypi::CoreMetadata meta;
    try {
        meta = yv::pypi::CoreMetadata::parse(*content);
    } catch (const std::exception& e) {
        return MetadataError(MetadataError::Kind::InvalidMetadata,
                             std::string("Invalid METADATA: ") + e.what(),
                             archive_path.string(), filename_str);
    }

    if (expected_stem.has_value()) {
        if (auto err = validate_metadata(*expected_stem, meta, filename_str);
            err.has_value()) {
            return *err;
        }
    }
    return meta;
}

} // namespace yv::metadata::detail
