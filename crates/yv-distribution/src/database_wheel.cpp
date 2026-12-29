// Реализация DistributionDatabase: get_or_build_wheel, fetch_package_versions,
// многопоточная пакетная предзагрузка и совместимый API.

#include "yv/distribution/database.hpp"

#include "yv/build_backend.hpp"
#include "yv/client.hpp"
#include "yv/extract.hpp"
#include "yv/fs.hpp"

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <set>
#include <system_error>

namespace yv::dist {

namespace fs = std::filesystem;

// ============================================================
// get_or_build_wheel
// ============================================================

std::variant<LocalWheel, DistError> DistributionDatabase::get_or_build_wheel(
    const Dist& dist,
    const std::string& package_name,
    HashPolicy hash_policy) {
    const std::string key = metadata_cache_key(dist, package_name);
    {
        std::lock_guard<std::mutex> lock(cache_mutex_);
        if (auto it = wheel_cache_.find(key); it != wheel_cache_.end()) {
            LocalWheel cached = it->second;
            cached.from_cache = true;
            return cached;
        }
    }

    // --- Собранный дистрибутив (wheel) ---
    if (dist.is_built()) {
        const auto& built = dist.as_built();
        std::variant<LocalWheel, DistError> result;

        if (built.is_registry()) {
            const auto& reg = built.as_registry();
            if (reg.wheels.empty()) {
                result = DistError(DistErrorKind::NotFound,
                                   "No compatible wheels for registry dist: " + package_name);
            } else if (auto cached = wheel_index_.find_built_wheel(built, package_name, true)) {
                result = *cached;
            } else {
                result = wheel_index_.download_and_unpack_registry_wheel(
                    reg.best_wheel(), package_name, hash_policy);
            }
        } else if (built.is_direct_url()) {
            if (auto cached = wheel_index_.find_built_wheel(built, package_name, false)) {
                result = *cached;
            } else {
                result = wheel_index_.download_and_unpack_direct_wheel(
                    built.as_direct_url(), package_name, hash_policy);
            }
        } else if (built.is_path()) {
            const auto& p = built.as_path();
            auto bucket = BuiltWheelIndex::wheel_cache(built, package_name, cache_.root());
            fs::path wheel_file = fs::path(p.install_path);
            if (fs::is_directory(wheel_file)) {
                wheel_file /= p.filename;
            }
            auto ci = SourceDistBuilder::compute_path_cache_info(wheel_file);
            result = wheel_index_.unpack_local_wheel(
                wheel_file, p.filename, package_name, bucket, ci, hash_policy);
        } else if (built.is_git_path()) {
            const auto& g = built.as_git_path();
            auto bucket = BuiltWheelIndex::wheel_cache(built, package_name, cache_.root());
            fs::path wheel_file = fs::path(g.install_path);
            if (fs::is_directory(wheel_file)) {
                wheel_file /= g.filename;
            }
            auto ci = SourceDistBuilder::compute_path_cache_info(wheel_file);
            result = wheel_index_.unpack_local_wheel(
                wheel_file, g.filename, package_name, bucket, ci, hash_policy);
        } else {
            result = DistError(DistErrorKind::BuildError, "Unsupported BuiltDist variant");
        }

        if (std::holds_alternative<LocalWheel>(result)) {
            std::lock_guard<std::mutex> lock(cache_mutex_);
            wheel_cache_[key] = std::get<LocalWheel>(result);
        }
        return result;
    }

    // --- Исходный дистрибутив (sdist / каталог / Git) ---
    const auto& sdist = dist.as_source();
    auto prep_var = source_builder_.prepare_source_tree(sdist, hash_policy);
    if (auto* err = std::get_if<DistError>(&prep_var)) {
        return *err;
    }
    PreparedSourceTree tree = std::move(std::get<PreparedSourceTree>(prep_var));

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

    auto out_tmp = cache_.build_dir();
    fs::path built_wheel_path;
    const bool editable = sdist.is_editable();

    // 1. Нативный C++ бэкенд (yv_build / uv_build) — без Python!
    if (tree.build_system.is_native_backend()) {
        auto settings = yv::build_backend::BuildBackendSettings::from_source_tree(tree.root);
        try {
            std::string filename =
                editable ? yv::build_backend::build_editable(tree.root, out_tmp.path(), settings)
                         : yv::build_backend::build_wheel(tree.root, out_tmp.path(), settings);
            built_wheel_path = out_tmp.path() / filename;
        } catch (const std::exception& e) {
            return DistError(DistErrorKind::BuildError,
                             std::string("Native build failed for `") + package_name +
                                 "`: " + e.what());
        }
    }
    // 2. Внешний PEP 517 хук сборки.
    else if (hooks_.build_wheel) {
        WheelBuildHookInput input;
        input.source_root = tree.root;
        input.build_backend = tree.build_system.build_backend;
        input.backend_path = tree.build_system.backend_path;
        input.build_system_requires = tree.build_system.requires_raw;
        input.config_settings = hooks_.config_settings;
        input.editable = editable;
        input.output_dir = out_tmp.path();

        auto hook_res = hooks_.build_wheel(input);
        if (auto* err_msg = std::get_if<std::string>(&hook_res)) {
            return DistError(DistErrorKind::BuildError, *err_msg);
        }
        built_wheel_path = std::get<fs::path>(hook_res);
    } else {
        return DistError(DistErrorKind::BuildError,
                         "Building wheel for `" + package_name +
                             "` requires a build backend or hook");
    }

    if (!fs::exists(built_wheel_path)) {
        return DistError(DistErrorKind::BuildError,
                         "Build backend did not produce wheel file for `" + package_name + "`");
    }

    yv::cache::WheelCacheKind kind = yv::cache::WheelCacheKind::Path;
    if (editable) {
        kind = yv::cache::WheelCacheKind::Editable;
    } else if (sdist.is_registry() || sdist.is_direct_url()) {
        kind = yv::cache::WheelCacheKind::Url;
    } else if (sdist.is_git()) {
        kind = yv::cache::WheelCacheKind::Git;
    }
    yv::cache::WheelCache bucket =
        (kind == yv::cache::WheelCacheKind::Git)
            ? yv::cache::WheelCache::git_from_url(sdist.cache_key(), "")
            : yv::cache::WheelCache::from_url(kind, sdist.cache_key());

    auto lw_var = wheel_index_.unpack_local_wheel(
        built_wheel_path, built_wheel_path.filename().string(), package_name,
        bucket, tree.cache_info, hash_policy);
    if (auto* lw = std::get_if<LocalWheel>(&lw_var)) {
        // Исходный built_wheel_path лежит во временном out_tmp и будет удалён при выходе,
        // поэтому оставляем только постоянный распакованный каталог lw->target в archive-v0.
        lw->wheel_file.reset();
        std::lock_guard<std::mutex> lock(cache_mutex_);
        wheel_cache_[key] = *lw;
    }
    return lw_var;
}

// ============================================================
// fetch_package_versions / пакетная сборка wheel
// ============================================================

std::vector<File> DistributionDatabase::fetch_package_versions(
    const yv::PackageName& package_name,
    const IndexLocations& index_locations) {
    std::vector<File> files;
    std::set<std::string> seen_urls;

    for (const auto& idx : index_locations.indexes()) {
        if (idx.url().is_file()) {
            auto local_res = yv::client::FlatIndexClient::fetch_local_file(
                fs::path(idx.url().url().substr(7)));
            if (local_res.has_value()) {
                for (const auto& e : local_res->entries()) {
                    files.emplace_back(e.filename, FileLocation::absolute(e.url),
                                       yv::pypi::Hashes{});
                }
            }
            continue;
        }
        auto resp = client_.simple_version_info(package_name, idx.url());
        if (!resp) continue;
        for (const auto& meta : resp->files) {
            File f = File::from_simple_metadatum(meta);
            if (exclude_newer_.has_value() && f.upload_time_utc_ms().has_value()) {
                auto tp = std::chrono::system_clock::time_point(
                    std::chrono::milliseconds(*f.upload_time_utc_ms()));
                if (exclude_newer_->is_excluded(package_name, tp)) {
                    continue;
                }
            }
            files.push_back(std::move(f));
        }
    }

    if (!index_locations.flat_indexes().empty()) {
        yv::client::FlatIndexClient flat_client(client_.base_client(), cache_);
        auto flat = flat_client.fetch_all(index_locations);
        for (const auto* entry : flat.find_package_entries(package_name)) {
            if (!seen_urls.insert(entry->url).second) continue;
            yv::pypi::Hashes hashes = entry->hashes.value_or(yv::pypi::Hashes{});
            files.emplace_back(entry->filename, FileLocation::absolute(entry->url),
                               std::move(hashes));
        }
    }

    return files;
}

std::vector<std::pair<std::string, std::variant<LocalWheel, DistError>>>
DistributionDatabase::get_or_build_wheels_batch(
    const std::vector<std::pair<Dist, std::string>>& requests,
    HashPolicy hash_policy,
    std::size_t concurrency) {
    const std::size_t n = requests.size();
    std::vector<std::pair<std::string, std::variant<LocalWheel, DistError>>> results;
    results.reserve(n);
    for (const auto& [dist, name] : requests) {
        (void)dist;
        results.emplace_back(name, DistError(DistErrorKind::NotFound, "pending"));
    }
    if (n == 0) return results;

    std::size_t workers = concurrency > 0 ? concurrency : yv::threads::default_concurrency();
    workers = std::max<std::size_t>(1, std::min(workers, n));

    if (workers == 1) {
        for (std::size_t i = 0; i < n; ++i) {
            results[i].second = get_or_build_wheel(requests[i].first, requests[i].second, hash_policy);
        }
        return results;
    }

    yv::threads::ThreadPoolOptions opts;
    opts.num_threads = workers;
    yv::threads::ThreadPool pool(opts);
    pool.parallel_for(0, n, [&](std::size_t i) {
        results[i].second = get_or_build_wheel(requests[i].first, requests[i].second, hash_policy);
    });
    return results;
}

} // namespace yv::dist
