// Реализация BuiltWheelIndex: вычисление WheelCache, поиск в кэше и проверка хэшей.

#include "yv/distribution/registry_wheel.hpp"

#include "yv/distribution/source_dist.hpp"
#include "yv/extract.hpp"
#include "yv/fs.hpp"
#include "yv/git_types.hpp"

#include <algorithm>
#include <system_error>

namespace yv::dist {

namespace fs = std::filesystem;

// ============================================================
// LocalWheel
// ============================================================

std::optional<yv::PackageName> LocalWheel::package_name() const {
    if (!parsed_filename.has_value()) return std::nullopt;
    return parsed_filename->name;
}

std::optional<yv::Version> LocalWheel::version() const {
    if (!parsed_filename.has_value()) return std::nullopt;
    return parsed_filename->version;
}

// ============================================================
// BuiltWheelIndex
// ============================================================

BuiltWheelIndex::BuiltWheelIndex(yv::cache::Cache& cache, yv::client::RegistryClient& client)
    : cache_(cache), client_(client) {}

yv::cache::WheelCache BuiltWheelIndex::wheel_cache(
    const BuiltDist& dist,
    const std::string& package_name,
    const fs::path& /*cache_root*/) {
    if (dist.is_registry()) {
        const auto& reg = dist.as_registry();
        if (!reg.wheels.empty()) {
            const auto& w = reg.best_wheel();
            if (w.index.is_default_pypi()) {
                return yv::cache::WheelCache::pypi();
            }
            return yv::cache::WheelCache::from_url(yv::cache::WheelCacheKind::Index,
                                                   w.index.canonical_string());
        }
        return yv::cache::WheelCache::pypi();
    }
    if (dist.is_direct_url()) {
        const auto& w = dist.as_direct_url();
        return yv::cache::WheelCache::from_url(yv::cache::WheelCacheKind::Url, w.url);
    }
    if (dist.is_path()) {
        const auto& w = dist.as_path();
        return yv::cache::WheelCache::from_url(yv::cache::WheelCacheKind::Path, w.install_path);
    }
    if (dist.is_git_path()) {
        const auto& w = dist.as_git_path();
        std::string sha;
        auto parsed = yv::git::GitUrl::parse(w.git_url);
        if (auto* g = std::get_if<yv::git::GitUrl>(&parsed)) {
            if (g->precise().has_value()) {
                sha = g->precise()->as_str();
            }
        }
        return yv::cache::WheelCache::git_from_url(w.git_url, sha);
    }
    (void)package_name;
    return yv::cache::WheelCache::pypi();
}

fs::path BuiltWheelIndex::wheel_cache_dir(const BuiltDist& dist,
                                          const std::string& package_name) {
    auto wc = wheel_cache(dist, package_name, {});
    return wc.wheel_dir(package_name);
}

std::optional<LocalWheel> BuiltWheelIndex::find_by_filename(
    const yv::cache::WheelCache& cache_bucket,
    const std::string& package_name,
    const std::string& wheel_filename) const {
    fs::path link = cache_.bucket(yv::cache::CacheBucket::Wheels) /
                    cache_bucket.root() / fs::path(package_name) / fs::path(wheel_filename);
    std::error_code ec;
    fs::path target = cache_.resolve_link(link);
    if (!target.empty() && fs::is_directory(target, ec)) {
        LocalWheel lw;
        lw.target = target;
        lw.filename = wheel_filename;
        lw.from_cache = true;
        auto parsed = yv::filename::WheelFilename::parse(wheel_filename);
        if (auto* wf = std::get_if<yv::filename::WheelFilename>(&parsed)) {
            lw.parsed_filename = *wf;
        }
        auto mtime = fs::last_write_time(target, ec);
        if (!ec) {
            lw.modified = std::chrono::clock_cast<std::chrono::system_clock>(mtime);
        }
        return lw;
    }
    return std::nullopt;
}

std::optional<LocalWheel> BuiltWheelIndex::find_built_wheel(
    const BuiltDist& dist,
    const std::string& package_name,
    bool check_freshness) const {
    const std::string filename = dist.filename();
    const yv::cache::WheelCache bucket = wheel_cache(dist, package_name, cache_.root());
    auto found = find_by_filename(bucket, package_name, filename);
    if (!found) return std::nullopt;

    std::error_code ec;
    if (dist.is_registry()) {
        const auto& reg = dist.as_registry();
        if (!reg.wheels.empty() && reg.best_wheel().file) {
            found->hashes = reg.best_wheel().file->hashes();
        }
    } else if (dist.is_direct_url()) {
        const auto& u = dist.as_direct_url().url;
        if (auto frag = u.find('#'); frag != std::string::npos) {
            if (auto h = yv::pypi::Hashes::parse_url_fragment(u.substr(frag + 1))) {
                found->hashes = *h;
            }
        }
        found->cache_info = std::nullopt;
    } else if (dist.is_path()) {
        const auto& p = dist.as_path();
        fs::path wheel_file(p.install_path);
        if (fs::is_directory(wheel_file, ec)) {
            wheel_file /= p.filename;
        }
        if (fs::exists(wheel_file, ec)) {
            found->hashes.insert(yv::pypi::HashDigest(yv::pypi::HashAlgorithm::Sha256,
                                                      yv::extract::sha256_file_hex(wheel_file)));
        }
        auto cur = SourceDistBuilder::compute_path_cache_info(wheel_file);
        if (check_freshness && cur.has_value()) {
            auto cached = cache_.must_revalidate()
                              ? std::nullopt
                              : std::optional<yv::cache_info::CacheInfo>(
                                    yv::cache_info::CacheInfo::from_path(found->target));
            if (cached.has_value() && cached->is_stale_compared_to(*cur)) {
                return std::nullopt;
            }
        }
        found->cache_info = cur;
    } else if (dist.is_git_path()) {
        const auto& g = dist.as_git_path();
        fs::path wheel_file(g.install_path);
        if (fs::is_directory(wheel_file, ec)) {
            wheel_file /= g.filename;
        }
        if (fs::exists(wheel_file, ec)) {
            found->hashes.insert(yv::pypi::HashDigest(yv::pypi::HashAlgorithm::Sha256,
                                                      yv::extract::sha256_file_hex(wheel_file)));
        }
        if (check_freshness) {
            found->cache_info = SourceDistBuilder::compute_path_cache_info(wheel_file);
        }
    }
    return found;
}

std::optional<DistError> BuiltWheelIndex::verify_hashes(
    const fs::path& file_path,
    const yv::pypi::Hashes& expected,
    HashPolicy policy) {
    if (policy == HashPolicy::None) {
        return std::nullopt;
    }
    auto digests = expected.to_hash_digests();
    if (digests.is_empty()) {
        if (policy == HashPolicy::Require || policy == HashPolicy::Validate) {
            return DistError(DistErrorKind::HashMismatch,
                             "No hashes provided for `" + file_path.filename().string() + "`");
        }
        return std::nullopt;
    }
    for (const auto& digest : digests) {
        if (!digest.verify_file(file_path)) {
            return DistError(DistErrorKind::HashMismatch,
                             "Hash mismatch for `" + file_path.filename().string() +
                                 "`: expected " + digest.to_string());
        }
    }
    return std::nullopt;
}

} // namespace yv::dist
