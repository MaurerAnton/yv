// Реализация распаковки, скачивания и чтения метаданных BuiltWheelIndex.

#include "yv/distribution/registry_wheel.hpp"
#include "yv/distribution/source_dist.hpp"

#include "yv/client/linehaul.hpp"
#include "yv/extract.hpp"
#include "yv/fs.hpp"
#include "yv/metadata.hpp"

#include <algorithm>
#include <system_error>

namespace yv::dist {

namespace fs = std::filesystem;

namespace {

fs::path wheel_link_path(const yv::cache::Cache& cache,
                         const yv::cache::WheelCache& bucket,
                         const std::string& package_name,
                         const std::string& wheel_filename) {
    return cache.bucket(yv::cache::CacheBucket::Wheels) /
           bucket.root() / fs::path(package_name) / fs::path(wheel_filename);
}

std::optional<yv::filename::WheelFilename> try_parse_wheel_filename(const std::string& filename) {
    auto parsed = yv::filename::WheelFilename::parse(filename);
    if (auto* wf = std::get_if<yv::filename::WheelFilename>(&parsed)) {
        return *wf;
    }
    return std::nullopt;
}

} // namespace

std::variant<LocalWheel, DistError> BuiltWheelIndex::unpack_into_cache(
    const fs::path& wheel_file,
    const std::string& wheel_filename,
    const std::string& package_name,
    const yv::cache::WheelCache& bucket,
    const std::optional<yv::cache_info::CacheInfo>& cache_info,
    const yv::pypi::Hashes& hashes) {
    fs::path link = wheel_link_path(cache_, bucket, package_name, wheel_filename);

    // Если ссылка уже валидна — переиспользуем распакованный архив.
    fs::path existing = cache_.resolve_link(link);
    std::error_code ec;
    if (!existing.empty() && fs::is_directory(existing, ec)) {
        LocalWheel lw;
        lw.target = existing;
        lw.wheel_file = wheel_file;
        lw.filename = wheel_filename;
        lw.hashes = hashes;
        lw.cache_info = cache_info;
        lw.from_cache = true;
        lw.parsed_filename = try_parse_wheel_filename(wheel_filename);
        auto mtime = fs::last_write_time(existing, ec);
        if (!ec) {
            lw.modified = std::chrono::clock_cast<std::chrono::system_clock>(mtime);
        }
        return lw;
    }

    // Распаковываем во временный каталог, затем атомарно переносим в archive-v0.
    auto temp_dir = cache_.build_dir();
    try {
        yv::extract::ExtractOptions opts;
        opts.validate_paths = true;
        opts.preserve_permissions = true;
        (void)yv::extract::extract_zip(wheel_file, temp_dir.path(), opts);
    } catch (const std::exception& e) {
        return DistError(DistErrorKind::CacheError,
                         std::string("Failed to unpack wheel `") + wheel_filename +
                             "`: " + e.what());
    }

    yv::cache::ArchiveId archive_id = cache_.persist(temp_dir.path(), link);
    fs::path unpacked_dir = cache_.archive(archive_id);

    LocalWheel lw;
    lw.target = unpacked_dir;
    lw.wheel_file = wheel_file;
    lw.filename = wheel_filename;
    lw.hashes = hashes;
    lw.cache_info = cache_info;
    lw.from_cache = false;
    lw.parsed_filename = try_parse_wheel_filename(wheel_filename);
    auto mtime = fs::last_write_time(unpacked_dir, ec);
    if (!ec) {
        lw.modified = std::chrono::clock_cast<std::chrono::system_clock>(mtime);
    }
    return lw;
}

std::variant<LocalWheel, DistError> BuiltWheelIndex::download_and_unpack_registry_wheel(
    const RegistryBuiltWheel& wheel,
    const std::string& package_name,
    HashPolicy hash_policy) {
    if (!wheel.file) {
        return DistError(DistErrorKind::InvalidMetadata,
                         "Registry wheel has no File metadata: " + wheel.filename);
    }
    const yv::cache::WheelCache bucket =
        wheel.index.is_default_pypi()
            ? yv::cache::WheelCache::pypi()
            : yv::cache::WheelCache::from_url(yv::cache::WheelCacheKind::Index,
                                              wheel.index.canonical_string());

    if (!cache_.must_revalidate_package(package_name)) {
        if (auto cached = find_by_filename(bucket, package_name, wheel.filename)) {
            cached->hashes = wheel.file->hashes();
            return *cached;
        }
    }

    auto downloaded = client_.download_dist(*wheel.file, wheel.index);
    if (!downloaded || !fs::exists(*downloaded)) {
        return DistError(DistErrorKind::NetworkError,
                         "Failed to download wheel: " + wheel.filename);
    }

    if (auto err = verify_hashes(*downloaded, wheel.file->hashes(), hash_policy)) {
        return *err;
    }

    return unpack_into_cache(*downloaded, wheel.filename, package_name, bucket,
                             std::nullopt, wheel.file->hashes());
}

std::variant<LocalWheel, DistError> BuiltWheelIndex::download_and_unpack_direct_wheel(
    const DirectUrlBuiltDist& wheel,
    const std::string& package_name,
    HashPolicy hash_policy) {
    const yv::cache::WheelCache bucket =
        yv::cache::WheelCache::from_url(yv::cache::WheelCacheKind::Url, wheel.url);

    if (!cache_.must_revalidate_package(package_name)) {
        if (auto cached = find_by_filename(bucket, package_name, wheel.filename)) {
            return *cached;
        }
    }

    fs::path dl_dir = cache_.bucket(yv::cache::CacheBucket::Wheels) / "url" /
                      yv::cache_key::cache_digest(wheel.url);
    std::error_code ec;
    fs::create_directories(dl_dir, ec);
    fs::path dest = dl_dir / fs::path(wheel.filename);

    yv::client::HttpRequest req;
    req.url = wheel.url;
    req.method = "GET";
    req.output_path = dest.string();
    try {
        auto resp = client_.base_client().execute(req);
        if (!resp.is_success() || !fs::exists(dest, ec)) {
            return DistError(DistErrorKind::NetworkError,
                             "Failed to download wheel from URL: " + wheel.url);
        }
    } catch (const std::exception& e) {
        return DistError(DistErrorKind::NetworkError,
                         std::string("Failed to download wheel from URL: ") + e.what());
    }

    yv::pypi::Hashes hashes;
    if (auto frag = wheel.url.find('#'); frag != std::string::npos) {
        if (auto parsed_h = yv::pypi::Hashes::parse_url_fragment(wheel.url.substr(frag + 1))) {
            hashes = *parsed_h;
        }
    } else {
        hashes.insert(yv::pypi::HashDigest(yv::pypi::HashAlgorithm::Sha256,
                                           yv::extract::sha256_file_hex(dest)));
    }

    if (auto err = verify_hashes(dest, hashes, hash_policy)) {
        return *err;
    }

    return unpack_into_cache(dest, wheel.filename, package_name, bucket, std::nullopt, hashes);
}

std::variant<LocalWheel, DistError> BuiltWheelIndex::unpack_local_wheel(
    const fs::path& wheel_path,
    const std::string& wheel_filename,
    const std::string& package_name,
    const yv::cache::WheelCache& cache_bucket,
    const std::optional<yv::cache_info::CacheInfo>& cache_info,
    HashPolicy hash_policy) {
    std::error_code ec;
    if (!fs::exists(wheel_path, ec)) {
        return DistError(DistErrorKind::NotFound,
                         "Local wheel file not found: " + wheel_path.string());
    }

    if (cache_info.has_value()) {
        fs::path link = wheel_link_path(cache_, cache_bucket, package_name, wheel_filename);
        fs::path existing = cache_.resolve_link(link);
        if (!existing.empty() && fs::is_directory(existing, ec) &&
            SourceDistBuilder::is_cache_info_fresh(cache_info,
                                                   yv::cache_info::CacheInfo::from_file(wheel_path))) {
            LocalWheel lw;
            lw.target = existing;
            lw.wheel_file = wheel_path;
            lw.filename = wheel_filename;
            lw.cache_info = cache_info;
            lw.from_cache = true;
            lw.parsed_filename = try_parse_wheel_filename(wheel_filename);
            return lw;
        }
    }

    yv::pypi::Hashes hashes;
    hashes.insert(yv::pypi::HashDigest(yv::pypi::HashAlgorithm::Sha256,
                                       yv::extract::sha256_file_hex(wheel_path)));
    if (auto err = verify_hashes(wheel_path, hashes, hash_policy)) {
        return *err;
    }
    return unpack_into_cache(wheel_path, wheel_filename, package_name,
                             cache_bucket, cache_info, hashes);
}

std::variant<yv::pypi::CoreMetadata, DistError> BuiltWheelIndex::extract_wheel_core_metadata(
    const LocalWheel& local) {
    std::error_code ec;
    if (fs::is_directory(local.target, ec)) {
        fs::path dist_info;
        for (const auto& entry : fs::directory_iterator(local.target, ec)) {
            if (ec) break;
            if (entry.is_directory(ec) && entry.path().extension() == ".dist-info") {
                if (!dist_info.empty()) {
                    return DistError(DistErrorKind::InvalidMetadata,
                                     "Multiple .dist-info directories in wheel: " + local.filename);
                }
                dist_info = entry.path();
            }
        }
        if (dist_info.empty()) {
            return DistError(DistErrorKind::InvalidMetadata,
                             "No .dist-info directory in wheel: " + local.filename);
        }
        auto meta_var = yv::metadata::read_flat_wheel_metadata(dist_info);
        if (auto* core = std::get_if<yv::pypi::CoreMetadata>(&meta_var)) {
            return *core;
        }
        return DistError(DistErrorKind::InvalidMetadata,
                         std::get<yv::metadata::MetadataError>(meta_var).what());
    }

    if (local.wheel_file.has_value() && fs::exists(*local.wheel_file, ec)) {
        auto meta_var = yv::metadata::read_wheel_metadata(*local.wheel_file);
        if (auto* core = std::get_if<yv::pypi::CoreMetadata>(&meta_var)) {
            return *core;
        }
        return DistError(DistErrorKind::InvalidMetadata,
                         std::get<yv::metadata::MetadataError>(meta_var).what());
    }

    return DistError(DistErrorKind::NotFound,
                     "Neither unpacked directory nor wheel file exists for: " + local.filename);
}

std::optional<CachedWheelMetadata> BuiltWheelIndex::find_cached_metadata(
    const BuiltDist& dist,
    const std::string& package_name) const {
    if (dist.is_registry()) {
        const auto& reg = dist.as_registry();
        if (reg.wheels.empty()) return std::nullopt;
        const auto& wheel = reg.best_wheel();
        if (!wheel.file || !wheel.parsed_filename.has_value()) return std::nullopt;
        auto cached = client_.cached_wheel_metadata(*wheel.parsed_filename,
                                                    *wheel.file,
                                                    wheel.index,
                                                    yv::client::CachePolicy::Offline);
        if (!cached) return std::nullopt;
        CachedWheelMetadata out;
        out.core = cached->core;
        out.resolution = cached->resolution;
        out.source = cached->from_sidecar ? "sidecar" : "cache";
        return out;
    }

    if (auto local = find_built_wheel(dist, package_name, false)) {
        auto meta_var = extract_wheel_core_metadata(*local);
        if (auto* core = std::get_if<yv::pypi::CoreMetadata>(&meta_var)) {
            CachedWheelMetadata out;
            out.core = *core;
            out.resolution = yv::pypi::ResolutionMetadata::from_core_metadata(out.core);
            out.source = "unpacked";
            return out;
        }
    }
    return std::nullopt;
}

} // namespace yv::dist
