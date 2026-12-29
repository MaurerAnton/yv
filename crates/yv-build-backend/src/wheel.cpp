// yv-build-backend: сборка wheel (PEP 427), editable wheel (PEP 660) и prepare_metadata

#include "yv/build_backend/wheel.hpp"
#include "yv/build_backend/archive_writer.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <vector>

namespace yv::build_backend {

namespace {

void add_metadata_files_to_zip(ZipDeterministicWriter& zip,
                               const std::filesystem::path& source_tree,
                               const PyProjectMetadata& meta,
                               std::string_view tag,
                               const std::filesystem::path& metadata_directory) {
    std::string dist_info = meta.dist_info_dir_name();
    std::string dist_info_prefix = dist_info + "/";

    if (!metadata_directory.empty()) {
        auto existing_dist_info = metadata_directory / dist_info;
        std::error_code ec;
        if (std::filesystem::is_directory(existing_dist_info, ec) && !ec) {
            std::vector<std::filesystem::directory_entry> ents;
            for (const auto& e : std::filesystem::directory_iterator(existing_dist_info, ec)) {
                if (ec) break;
                if (e.is_regular_file()) ents.push_back(e);
            }
            std::sort(ents.begin(), ents.end(), [](const auto& a, const auto& b) {
                return a.path().filename() < b.path().filename();
            });
            bool has_wheel = false;
            for (const auto& e : ents) {
                auto fn = e.path().filename().string();
                if (fn == "WHEEL") has_wheel = true;
                zip.add_file_from_disk(e.path(), dist_info_prefix + fn, false);
            }
            if (!has_wheel) {
                zip.add_string(dist_info_prefix + "WHEEL",
                               meta.to_wheel_file_string(tag, "yv-build-backend"), false);
            }
            return;
        }
    }

    zip.add_string(dist_info_prefix + "METADATA", meta.to_core_metadata_string(), false);
    zip.add_string(dist_info_prefix + "WHEEL", meta.to_wheel_file_string(tag, "yv-build-backend"), false);

    auto ep_txt = meta.to_entry_points_txt();
    if (!ep_txt.empty()) {
        zip.add_string(dist_info_prefix + "entry_points.txt", ep_txt, false);
    }

    for (const auto& lf : meta.license_files) {
        auto disk = source_tree / lf;
        std::error_code ec;
        if (std::filesystem::is_regular_file(disk, ec) && !ec) {
            zip.add_file_from_disk(disk, dist_info_prefix + "licenses/" + lf.generic_string(), false);
        }
    }
}

void write_text_file(const std::filesystem::path& path, const std::string& content) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        throw BuildBackendError(BuildBackendError::Kind::IoError,
                                "Failed to write `" + path.string() + "`");
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
}

} // namespace

// ============================================================================
// build_wheel
// ============================================================================

std::string build_wheel(const std::filesystem::path& source_tree,
                        const std::filesystem::path& wheel_directory,
                        const BuildBackendSettings& settings,
                        const std::filesystem::path& metadata_directory) {
    auto meta = PyProjectMetadata::from_source_tree(source_tree);
    meta.validate();

    const std::string tag = "py3-none-any";
    const std::string wheel_filename =
        meta.name.as_dist_info_name() + "-" + meta.version.to_string() + "-" + tag + ".whl";
    const auto wheel_path = wheel_directory / wheel_filename;

    ZipDeterministicWriter zip(deterministic_build_epoch());

    auto files = list_wheel_files(source_tree, settings, meta);
    for (const auto& entry : files) {
        zip.add_file_from_disk(entry.source_path, entry.wheel_path, entry.executable);
    }

    add_metadata_files_to_zip(zip, source_tree, meta, tag, metadata_directory);

    const std::string dist_info_prefix = meta.dist_info_dir_name() + "/";
    std::string record_content = format_record_csv(zip.records());
    record_content += dist_info_prefix + "RECORD,,\n";
    zip.add_string(dist_info_prefix + "RECORD", record_content, false);

    zip.finish(wheel_path);
    return wheel_filename;
}

// ============================================================================
// build_editable (PEP 660)
// ============================================================================

std::string build_editable(const std::filesystem::path& source_tree,
                           const std::filesystem::path& wheel_directory,
                           const BuildBackendSettings& settings) {
    auto meta = PyProjectMetadata::from_source_tree(source_tree);
    meta.validate();

    const std::string tag = "py3-none-any";
    const std::string wheel_filename =
        meta.name.as_dist_info_name() + "-" + meta.version.to_string() + "-" + tag + ".whl";
    const auto wheel_path = wheel_directory / wheel_filename;

    ZipDeterministicWriter zip(deterministic_build_epoch());

    auto module_root = settings.resolve_module_root(source_tree);
    std::error_code ec;
    auto abs_root = std::filesystem::absolute(module_root, ec);
    std::string root_str = ec ? module_root.generic_string() : abs_root.lexically_normal().generic_string();
    std::string pth_name = meta.name.as_dist_info_name() + ".pth";
    zip.add_string(pth_name, root_str + "\n", false);

    add_metadata_files_to_zip(zip, source_tree, meta, tag, {});

    const std::string dist_info_prefix = meta.dist_info_dir_name() + "/";
    std::string record_content = format_record_csv(zip.records());
    record_content += dist_info_prefix + "RECORD,,\n";
    zip.add_string(dist_info_prefix + "RECORD", record_content, false);

    zip.finish(wheel_path);
    return wheel_filename;
}

// ============================================================================
// prepare_metadata_for_build_wheel / editable
// ============================================================================

std::string prepare_metadata_for_build_wheel(const std::filesystem::path& source_tree,
                                             const std::filesystem::path& metadata_directory,
                                             const BuildBackendSettings& /*settings*/) {
    auto meta = PyProjectMetadata::from_source_tree(source_tree);
    meta.validate();

    const std::string dist_info_name = meta.dist_info_dir_name();
    const auto dist_info_path = metadata_directory / dist_info_name;
    std::error_code ec;
    std::filesystem::create_directories(dist_info_path, ec);
    if (ec) {
        throw BuildBackendError(BuildBackendError::Kind::IoError,
                                "Failed to create metadata directory `" + dist_info_path.string() + "`");
    }

    write_text_file(dist_info_path / "METADATA", meta.to_core_metadata_string());
    write_text_file(dist_info_path / "WHEEL", meta.to_wheel_file_string("py3-none-any", "yv-build-backend"));

    auto ep_txt = meta.to_entry_points_txt();
    if (!ep_txt.empty()) {
        write_text_file(dist_info_path / "entry_points.txt", ep_txt);
    }

    for (const auto& lf : meta.license_files) {
        auto src = source_tree / lf;
        auto dst = dist_info_path / "licenses" / lf;
        std::filesystem::create_directories(dst.parent_path(), ec);
        std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
    }

    return dist_info_name;
}

std::string prepare_metadata_for_build_editable(const std::filesystem::path& source_tree,
                                                const std::filesystem::path& metadata_directory,
                                                const BuildBackendSettings& settings) {
    return prepare_metadata_for_build_wheel(source_tree, metadata_directory, settings);
}

} // namespace yv::build_backend
