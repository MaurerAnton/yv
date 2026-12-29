// yv-build-backend: сборка детерминированного sdist (.tar.gz)

#include "yv/build_backend/source_dist.hpp"
#include "yv/build_backend/archive_writer.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace yv::build_backend {

namespace {

bool is_executable_file(const std::filesystem::path& p) {
    std::error_code ec;
    auto st = std::filesystem::status(p, ec);
    if (ec) return false;
    auto perms = st.permissions();
    return (perms & (std::filesystem::perms::owner_exec |
                     std::filesystem::perms::group_exec |
                     std::filesystem::perms::others_exec)) != std::filesystem::perms::none;
}

void collect_sdist_tree(const std::filesystem::path& source_tree,
                        const std::filesystem::path& current_dir,
                        const std::string& prefix,
                        const BuildBackendSettings& settings,
                        const PyProjectMetadata& metadata,
                        std::vector<SdistFileEntry>& out) {
    std::error_code ec;
    if (!std::filesystem::is_directory(current_dir, ec) || ec) return;

    std::vector<std::filesystem::directory_entry> entries;
    for (const auto& entry : std::filesystem::directory_iterator(current_dir, ec)) {
        if (ec) break;
        entries.push_back(entry);
    }
    std::sort(entries.begin(), entries.end(),
              [](const auto& a, const auto& b) { return a.path().filename() < b.path().filename(); });

    for (const auto& entry : entries) {
        auto path = entry.path();
        auto rel = std::filesystem::relative(path, source_tree, ec);
        if (ec) continue;
        auto rel_str = rel.generic_string();
        bool is_dir = entry.is_directory(ec);

        if (is_dir) {
            if (settings.is_default_excluded(rel, true)) continue;
            collect_sdist_tree(source_tree, path, prefix + "/" + path.filename().string(),
                               settings, metadata, out);
        } else if (entry.is_regular_file(ec)) {
            if (settings.is_default_excluded(rel, false)) continue;

            // pyproject.toml, README, license-файлы включаются всегда
            bool is_mandatory = (rel_str == "pyproject.toml");
            if (!is_mandatory && metadata.readme) {
                auto rd_rel = std::filesystem::relative(source_tree / metadata.readme->path, source_tree, ec);
                if (!ec && rd_rel.generic_string() == rel_str) {
                    is_mandatory = true;
                }
            }
            if (!is_mandatory) {
                for (const auto& lf : metadata.license_files) {
                    if (lf.generic_string() == rel_str) {
                        is_mandatory = true;
                        break;
                    }
                }
            }

            if (!is_mandatory && !settings.should_include_in_sdist(rel, false)) {
                continue;
            }

            std::uint64_t sz = 0;
            std::error_code sz_ec;
            sz = std::filesystem::file_size(path, sz_ec);
            if (sz_ec) sz = 0;
            out.push_back(SdistFileEntry{
                prefix + "/" + path.filename().string(),
                path,
                is_executable_file(path),
                static_cast<std::uint64_t>(sz),
            });
        }
    }
}

} // namespace

// ============================================================================
// list_sdist_files
// ============================================================================

std::vector<SdistFileEntry> list_sdist_files(const std::filesystem::path& source_tree,
                                             const BuildBackendSettings& settings) {
    auto meta = PyProjectMetadata::from_source_tree(source_tree);
    return list_sdist_files(source_tree, settings, meta);
}

std::vector<SdistFileEntry> list_sdist_files(const std::filesystem::path& source_tree,
                                             const BuildBackendSettings& settings,
                                             const PyProjectMetadata& metadata) {
    std::string prefix = metadata.name.as_dist_info_name() + "-" + metadata.version.to_string();
    std::vector<SdistFileEntry> files;
    std::set<std::string> seen_paths;

    // 1. Гарантированно включаем pyproject.toml, README и license-файлы
    auto add_mandatory = [&](const std::filesystem::path& rel_path) {
        if (rel_path.empty()) return;
        auto disk = source_tree / rel_path;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(disk, ec) || ec) return;
        auto rel_norm = std::filesystem::relative(disk, source_tree, ec);
        if (ec) return;
        std::string key = rel_norm.generic_string();
        if (!seen_paths.insert(key).second) return;
        auto sz = std::filesystem::file_size(disk, ec);
        files.push_back(SdistFileEntry{
            prefix + "/" + key,
            disk,
            is_executable_file(disk),
            ec ? 0ULL : static_cast<std::uint64_t>(sz),
        });
    };

    add_mandatory("pyproject.toml");
    if (metadata.readme) {
        add_mandatory(metadata.readme->path);
    }
    for (const auto& lf : metadata.license_files) {
        add_mandatory(lf);
    }

    // 2. Обходим всё дерево проекта, пропуская уже добавленные файлы
    std::vector<SdistFileEntry> walked;
    collect_sdist_tree(source_tree, source_tree, prefix, settings, metadata, walked);
    for (auto& e : walked) {
        // Извлекаем относительный путь внутри prefix
        std::string rel_key = e.archive_path;
        if (rel_key.size() > prefix.size() + 1) {
            rel_key = rel_key.substr(prefix.size() + 1);
        }
        if (seen_paths.insert(rel_key).second) {
            files.push_back(std::move(e));
        }
    }

    // Детерминированная сортировка по пути внутри архива
    std::sort(files.begin(), files.end(),
              [](const SdistFileEntry& a, const SdistFileEntry& b) {
                  return a.archive_path < b.archive_path;
              });
    return files;
}

// ============================================================================
// build_sdist
// ============================================================================

std::string build_sdist(const std::filesystem::path& source_tree,
                        const std::filesystem::path& sdist_directory,
                        const BuildBackendSettings& settings) {
    auto meta = PyProjectMetadata::from_source_tree(source_tree);
    meta.validate();

    std::string prefix = meta.name.as_dist_info_name() + "-" + meta.version.to_string();
    std::string sdist_filename = prefix + ".tar.gz";
    auto sdist_path = sdist_directory / sdist_filename;

    TarGzDeterministicWriter tar(deterministic_build_epoch());

    // 1. Файлы проекта (включая pyproject.toml, README, лицензии, исходники)
    auto files = list_sdist_files(source_tree, settings, meta);
    for (const auto& entry : files) {
        tar.add_file_from_disk(entry.source_path, entry.archive_path, entry.executable);
    }

    // 2. PKG-INFO (Core Metadata 2.4), вставляем в отсортированном месте (перед исходниками)
    tar.add_string(prefix + "/PKG-INFO", meta.to_core_metadata_string(), false);

    tar.finish(sdist_path);
    return sdist_filename;
}

} // namespace yv::build_backend
