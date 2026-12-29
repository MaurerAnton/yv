// Реализация DistributionDatabase (ядро): инициализация, кэш и get_or_build_wheel_metadata.

#include "yv/distribution/database.hpp"

#include "yv/build_backend.hpp"
#include "yv/client.hpp"
#include "yv/extract.hpp"
#include "yv/fs.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <system_error>

namespace yv::dist {

namespace fs = std::filesystem;

// ============================================================
// Конструкторы
// ============================================================

DistributionDatabase::DistributionDatabase(yv::client::RegistryClient& client,
                                           yv::cache::Cache& cache,
                                           std::string_view python_executable)
    : client_(client),
      cache_(cache),
      source_builder_(client, cache),
      wheel_index_(cache, client) {
    hooks_.python_executable = std::string(python_executable);
}

DistributionDatabase::DistributionDatabase(yv::client::RegistryClient& client,
                                           yv::cache::Cache& cache,
                                           BuildHooks hooks)
    : client_(client),
      cache_(cache),
      hooks_(std::move(hooks)),
      source_builder_(client, cache),
      wheel_index_(cache, client) {}

void DistributionDatabase::clear_memory_cache() {
    std::lock_guard<std::mutex> lock(cache_mutex_);
    metadata_cache_.clear();
    wheel_cache_.clear();
    registry_cache_.clear();
}

// ============================================================
// Вспомогательные методы
// ============================================================

std::string DistributionDatabase::metadata_cache_key(const Dist& dist,
                                                     const std::string& package_name) {
    if (dist.is_built()) {
        return "built:" + package_name + ":" + dist.as_built().cache_key();
    }
    return "src:" + package_name + ":" + dist.as_source().cache_key();
}

std::variant<WheelMetadata, DistError> DistributionDatabase::read_metadata_from_local_wheel(
    const LocalWheel& local,
    const std::string& /*expected_package*/) {
    auto meta_var = BuiltWheelIndex::extract_wheel_core_metadata(local);
    if (auto* err = std::get_if<DistError>(&meta_var)) {
        return *err;
    }
    auto& core = std::get<yv::pypi::CoreMetadata>(meta_var);
    WheelMetadata out;
    out.core = core;
    out.resolution = yv::pypi::ResolutionMetadata::from_core_metadata(core);
    out.source_kind = "unpacked";
    out.from_cache = local.from_cache;
    if (!local.target.empty() && fs::is_directory(local.target)) {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(local.target, ec)) {
            if (entry.is_directory(ec) && entry.path().extension() == ".dist-info") {
                out.dist_info_path = entry.path();
                break;
            }
        }
    }
    return out;
}

// ============================================================
// get_or_build_wheel_metadata
// ============================================================

std::variant<WheelMetadata, DistError> DistributionDatabase::get_or_build_wheel_metadata(
    const Dist& dist,
    const std::string& package_name,
    HashPolicy hash_policy) {
    const std::string key = metadata_cache_key(dist, package_name);
    {
        std::lock_guard<std::mutex> lock(cache_mutex_);
        if (auto it = metadata_cache_.find(key); it != metadata_cache_.end()) {
            WheelMetadata cached = it->second;
            cached.from_cache = true;
            return cached;
        }
    }

    // --- Для собранного дистрибутива (wheel) ---
    if (dist.is_built()) {
        const auto& built = dist.as_built();

        // 1. Быстрый путь через RegistryClient::cached_wheel_metadata (PEP 658 / PEP 714 sidecar).
        if (built.is_registry()) {
            const auto& reg = built.as_registry();
            if (!reg.wheels.empty()) {
                const auto& w = reg.best_wheel();
                if (w.file && w.parsed_filename.has_value()) {
                    auto meta = client_.cached_wheel_metadata(*w.parsed_filename,
                                                              *w.file,
                                                              w.index);
                    if (meta.has_value()) {
                        WheelMetadata out;
                        out.core = meta->core;
                        out.resolution = meta->resolution;
                        out.source_kind = meta->from_sidecar ? "sidecar" : "archive";
                        out.from_cache = false;
                        std::lock_guard<std::mutex> lock(cache_mutex_);
                        metadata_cache_[key] = out;
                        return out;
                    }
                }
            }
        }

        // 2. Поиск/скачивание и распаковка wheel.
        auto lw_var = get_or_build_wheel(dist, package_name, hash_policy);
        if (auto* err = std::get_if<DistError>(&lw_var)) {
            return *err;
        }
        auto meta_var = read_metadata_from_local_wheel(std::get<LocalWheel>(lw_var), package_name);
        if (auto* wm = std::get_if<WheelMetadata>(&meta_var)) {
            std::lock_guard<std::mutex> lock(cache_mutex_);
            metadata_cache_[key] = *wm;
        }
        return meta_var;
    }

    // --- Для исходного дистрибутива (sdist / локальный каталог / Git) ---
    const auto& sdist = dist.as_source();

    // Проверяем уже распакованный кэш исходников.
    if (auto cached_dir = source_builder_.find_cached_unpacked(sdist)) {
        if (auto static_meta = SourceDistBuilder::try_static_metadata(*cached_dir)) {
            if (!static_meta->has_dynamic_deps) {
                WheelMetadata out;
                out.core = static_meta->core;
                out.resolution = static_meta->resolution;
                out.source_kind = static_meta->from_pkg_info ? "pkg-info" : "static-pyproject";
                out.from_cache = true;
                out.from_static_metadata = true;
                std::lock_guard<std::mutex> lock(cache_mutex_);
                metadata_cache_[key] = out;
                return out;
            }
        }
    }

    auto prep_var = source_builder_.prepare_source_tree(sdist, hash_policy);
    if (auto* err = std::get_if<DistError>(&prep_var)) {
        return *err;
    }
    PreparedSourceTree tree = std::move(std::get<PreparedSourceTree>(prep_var));

    // Если локальный sdist-архив — распаковываем во временный каталог.
    if (fs::is_regular_file(tree.root)) {
        auto tmp = cache_.build_dir();
        fs::path unpacked = tmp.path() / "sdist";
        if (!SourceDistBuilder::extract_sdist_archive(tree.root, unpacked)) {
            return DistError(DistErrorKind::BuildError,
                             "Failed to extract sdist archive: " + tree.root.string());
        }
        tree.root = unpacked;
        tree.temp_dir = std::move(tmp);
        tree.build_system = BuildSystemSpec::from_source_dir(tree.root);
    }

    // 1. Быстрый статический путь метаданных (PKG-INFO / статический pyproject.toml).
    if (auto static_meta = SourceDistBuilder::try_static_metadata(tree.root)) {
        if (!static_meta->has_dynamic_deps) {
            WheelMetadata out;
            out.core = static_meta->core;
            out.resolution = static_meta->resolution;
            out.source_kind = static_meta->from_pkg_info ? "pkg-info" : "static-pyproject";
            out.from_static_metadata = true;
            if (tree.cache_info.has_value()) {
                try {
                    yv::cache::CacheEntry ci_entry(
                        source_builder_.cache_link_path(sdist).parent_path(), "cache_info.json");
                    fs::create_directories(ci_entry.dir());
                    auto s = tree.cache_info->to_json().dump();
                    std::ofstream ofs(ci_entry.path(), std::ios::binary | std::ios::trunc);
                    ofs.write(s.data(), static_cast<std::streamsize>(s.size()));
                } catch (...) {
                }
            }
            std::lock_guard<std::mutex> lock(cache_mutex_);
            metadata_cache_[key] = out;
            return out;
        }
    }

    // 2. Хук подготовки метаданных через PEP 517 бэкенд сборки.
    if (hooks_.prepare_metadata) {
        auto tmp = cache_.build_dir();
        fs::path meta_dir = tmp.path() / "metadata";
        fs::create_directories(meta_dir);

        MetadataHookInput input;
        input.source_root = tree.root;
        input.build_backend = tree.build_system.build_backend;
        input.backend_path = tree.build_system.backend_path;
        input.build_system_requires = tree.build_system.requires_raw;
        input.config_settings = hooks_.config_settings;
        input.editable = sdist.is_editable();
        input.metadata_directory = meta_dir;

        auto hook_res = hooks_.prepare_metadata(input);
        if (auto* err_msg = std::get_if<std::string>(&hook_res)) {
            return DistError(DistErrorKind::BuildError, *err_msg);
        }
        fs::path dist_info_dir = std::get<fs::path>(hook_res);
        auto meta_var = yv::metadata::read_flat_wheel_metadata(dist_info_dir);
        if (auto* err = std::get_if<yv::metadata::MetadataError>(&meta_var)) {
            return DistError(DistErrorKind::InvalidMetadata, err->what());
        }
        auto& core = std::get<yv::pypi::CoreMetadata>(meta_var);
        WheelMetadata out;
        out.core = core;
        out.resolution = yv::pypi::ResolutionMetadata::from_core_metadata(core);
        out.dist_info_path = dist_info_dir;
        out.source_kind = "pep517-prepare-metadata";
        std::lock_guard<std::mutex> lock(cache_mutex_);
        metadata_cache_[key] = out;
        return out;
    }

    // 3. Для нативного C++ бэкенда (yv_build / uv_build) метаданные готовятся без Python.
    if (tree.build_system.is_native_backend()) {
        auto tmp = cache_.build_dir();
        auto settings = yv::build_backend::BuildBackendSettings::from_source_tree(tree.root);
        std::string dist_info_name =
            yv::build_backend::prepare_metadata_for_build_wheel(tree.root, tmp.path(), settings);
        fs::path dist_info_dir = tmp.path() / dist_info_name;
        auto meta_var = yv::metadata::read_flat_wheel_metadata(dist_info_dir);
        if (auto* err = std::get_if<yv::metadata::MetadataError>(&meta_var)) {
            return DistError(DistErrorKind::InvalidMetadata, err->what());
        }
        auto& core = std::get<yv::pypi::CoreMetadata>(meta_var);
        WheelMetadata out;
        out.core = core;
        out.resolution = yv::pypi::ResolutionMetadata::from_core_metadata(core);
        out.dist_info_path = dist_info_dir;
        out.source_kind = "native-backend";
        std::lock_guard<std::mutex> lock(cache_mutex_);
        metadata_cache_[key] = out;
        return out;
    }

    return DistError(DistErrorKind::BuildError,
                     "Cannot determine metadata for source distribution `" + package_name +
                         "`: dynamic metadata requires a build hook");
}

} // namespace yv::dist
