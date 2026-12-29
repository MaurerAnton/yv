// Реализация SourceDistBuilder: проверка свежести CacheInfo и подготовка дерева исходников
// (локальный каталог, локальный архив, Git, прямой URL, реестровый sdist).

#include "yv/distribution/registry_wheel.hpp"
#include "yv/distribution/source_dist.hpp"

#include "yv/cache_key.hpp"
#include "yv/client/linehaul.hpp"
#include "yv/extract.hpp"
#include "yv/fs.hpp"
#include "yv/unix.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

namespace yv::dist {

namespace fs = std::filesystem;

namespace {

std::string read_file_str(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

} // namespace

SourceDistBuilder::SourceDistBuilder(yv::client::RegistryClient& client, yv::cache::Cache& cache)
    : client_(client), cache_(cache) {}

bool SourceDistBuilder::is_cache_info_fresh(
    const std::optional<yv::cache_info::CacheInfo>& cached,
    const yv::cache_info::CacheInfo& current) {
    if (!cached.has_value() || cached->is_empty()) {
        return false;
    }
    return !cached->is_stale_compared_to(current);
}

std::optional<yv::cache_info::CacheInfo> SourceDistBuilder::compute_path_cache_info(
    const fs::path& path,
    std::string_view pyproject_toml) {
    try {
        if (!fs::exists(path)) return std::nullopt;
        if (fs::is_regular_file(path)) {
            return yv::cache_info::CacheInfo::from_file(path);
        }
        if (fs::is_directory(path)) {
            yv::cache_info::CacheInfoConfig cfg;
            if (!pyproject_toml.empty()) {
                std::vector<yv::cache_info::CacheKeyEntry> keys;
                try {
                    keys = yv::cache_info::parse_cache_keys_from_toml(pyproject_toml);
                } catch (...) {
                    keys.clear();
                }
                if (!keys.empty()) {
                    cfg.explicit_cache_keys = &keys;
                }
                auto res = yv::cache_info::compute_staleness(path, cfg);
                return res.current;
            }
            return yv::cache_info::CacheInfo::from_directory(path);
        }
    } catch (...) {
    }
    return std::nullopt;
}

fs::path SourceDistBuilder::cache_link_path(const SourceDist& sdist) const {
    std::string pkg = sdist.name().value_or("unknown");
    yv::cache_key::CacheKeyHasher h;
    h.write_str(sdist.cache_key());
    std::string digest = yv::cache_key::u64_to_le_hex(h.finish());
    return cache_.bucket(yv::cache::CacheBucket::SourceDistributions) /
           fs::path("sdists-v9") / fs::path(pkg) / fs::path(digest);
}

bool SourceDistBuilder::extract_sdist_archive(const fs::path& archive,
                                              const fs::path& dest_dir) {
    std::error_code ec;
    fs::create_directories(dest_dir, ec);
    if (ec) return false;

    auto fmt = yv::extract::detect_format(archive);
    if (!fmt) return false;

    try {
        yv::extract::ExtractOptions opts;
        opts.validate_paths = true;
        opts.preserve_permissions = false;
        auto res = yv::extract::extract_archive_with_options(archive, dest_dir, *fmt, opts);
        if (!res.top_level_dir.has_value()) {
            return true;
        }
        fs::path top = *res.top_level_dir;
        if (fs::is_directory(top, ec)) {
            fs::path tmp = dest_dir.parent_path() / (dest_dir.filename().string() + ".unpacked");
            fs::remove_all(tmp, ec);
            fs::rename(top, tmp, ec);
            if (!ec) {
                fs::remove_all(dest_dir, ec);
                fs::rename(tmp, dest_dir, ec);
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

std::optional<fs::path> SourceDistBuilder::find_cached_unpacked(const SourceDist& sdist) {
    fs::path link = cache_link_path(sdist);
    fs::path resolved = cache_.resolve_link(link);
    if (!resolved.empty() && fs::is_directory(resolved)) {
        return resolved;
    }
    return std::nullopt;
}

std::variant<PreparedSourceTree, DistError> SourceDistBuilder::prepare_source_tree(
    const SourceDist& sdist,
    HashPolicy hash_policy) {
    PreparedSourceTree out;
    out.dist_name = sdist.name().value_or("unknown");

    // --- 1. Локальный каталог (DirectorySourceDist) ---
    if (auto* dir_dist = std::get_if<DirectorySourceDist>(&sdist.inner())) {
        fs::path root(dir_dist->install_path);
        if (dir_dist->subdirectory.has_value() && !dir_dist->subdirectory->empty()) {
            root /= *dir_dist->subdirectory;
        }
        if (!fs::exists(root)) {
            return DistError(DistErrorKind::NotFound,
                             "Local directory not found: " + root.string());
        }
        std::string pyproject_text;
        std::error_code ec;
        if (fs::exists(root / "pyproject.toml", ec)) {
            pyproject_text = read_file_str(root / "pyproject.toml");
        }
        out.root = root;
        out.cache_info = compute_path_cache_info(root, pyproject_text);
        out.build_system = BuildSystemSpec::from_source_dir(root);
        return out;
    }

    // --- 2. Локальный sdist-архив (PathSourceDist) ---
    if (auto* path_dist = std::get_if<PathSourceDist>(&sdist.inner())) {
        fs::path archive(path_dist->install_path);
        if (!fs::exists(archive)) {
            return DistError(DistErrorKind::NotFound,
                             "Local source distribution not found: " + archive.string());
        }
        out.cache_info = compute_path_cache_info(archive);
        out.root = archive;
        out.build_system = BuildSystemSpec::from_source_dir(archive);
        return out;
    }

    // --- 3. Git-источник (GitPathSourceDist / GitDirectorySourceDist) ---
    if (auto* git_path = std::get_if<GitPathSourceDist>(&sdist.inner())) {
        yv::git::GitUrl gurl = git_path->parsed_git_url.has_value()
                                   ? *git_path->parsed_git_url
                                   : yv::git::GitUrl::parse_or_throw(git_path->git_url);
        yv::git::GitSource source(gurl, cache_.bucket(yv::cache::CacheBucket::Git), git_settings_);
        try {
            auto fetched = source.fetch();
            out.root = fetched.path();
            out.build_system = BuildSystemSpec::from_source_dir(out.root);
            return out;
        } catch (const std::exception& e) {
            return DistError(DistErrorKind::NetworkError,
                             std::string("Failed to fetch Git source: ") + e.what());
        }
    }

    if (auto* git_dir = std::get_if<GitDirectorySourceDist>(&sdist.inner())) {
        yv::git::GitUrl gurl = git_dir->parsed_git_url.has_value()
                                   ? *git_dir->parsed_git_url
                                   : yv::git::GitUrl::parse_or_throw(git_dir->git_url);
        yv::git::GitSource source(gurl, cache_.bucket(yv::cache::CacheBucket::Git), git_settings_);
        try {
            auto fetched = source.fetch();
            fs::path root = fetched.path();
            if (git_dir->subdirectory.has_value()) {
                root /= *git_dir->subdirectory;
            }
            out.root = root;
            out.build_system = BuildSystemSpec::from_source_dir(out.root);
            return out;
        } catch (const std::exception& e) {
            return DistError(DistErrorKind::NetworkError,
                             std::string("Failed to fetch Git source: ") + e.what());
        }
    }

    // --- 4. Прямой URL sdist (DirectUrlSourceDist) ---
    if (auto* url_dist = std::get_if<DirectUrlSourceDist>(&sdist.inner())) {
        auto tmp = cache_.build_dir();
        fs::path archive_path = tmp.path() / "sdist_archive";
        yv::client::HttpRequest req;
        req.url = url_dist->url;
        req.method = "GET";
        req.output_path = archive_path.string();
        try {
            auto resp = client_.base_client().execute(req);
            if (!resp.is_success() || !fs::exists(archive_path)) {
                return DistError(DistErrorKind::NetworkError,
                                 "Failed to download sdist from URL: " + url_dist->url);
            }
        } catch (const std::exception& e) {
            return DistError(DistErrorKind::NetworkError,
                             std::string("Failed to download sdist: ") + e.what());
        }
        fs::path unpack_dir = tmp.path() / "unpacked";
        if (!extract_sdist_archive(archive_path, unpack_dir)) {
            return DistError(DistErrorKind::BuildError,
                             "Failed to extract downloaded sdist archive");
        }
        fs::path root = unpack_dir;
        if (url_dist->subdirectory.has_value()) {
            root /= *url_dist->subdirectory;
        }
        out.root = root;
        out.temp_dir = std::move(tmp);
        out.build_system = BuildSystemSpec::from_source_dir(out.root);
        return out;
    }

    // --- 5. Реестровый sdist (RegistrySourceDist) ---
    if (auto* reg_dist = std::get_if<RegistrySourceDist>(&sdist.inner())) {
        if (!reg_dist->file) {
            return DistError(DistErrorKind::InvalidMetadata,
                             "Registry source distribution has no File metadata");
        }
        auto dl = client_.download_dist(*reg_dist->file, reg_dist->index);
        if (!dl) {
            return DistError(DistErrorKind::NetworkError,
                             "Failed to download sdist: " + reg_dist->file->filename());
        }
        if (auto err = BuiltWheelIndex::verify_hashes(*dl, reg_dist->file->hashes(), hash_policy)) {
            return *err;
        }
        auto tmp = cache_.build_dir();
        fs::path unpack_dir = tmp.path() / "unpacked";
        if (!extract_sdist_archive(*dl, unpack_dir)) {
            return DistError(DistErrorKind::BuildError,
                             "Failed to extract registry sdist: " + reg_dist->file->filename());
        }
        out.root = unpack_dir;
        out.temp_dir = std::move(tmp);
        out.build_system = BuildSystemSpec::from_source_dir(out.root);
        return out;
    }

    return DistError(DistErrorKind::NotFound, "Unsupported SourceDist variant");
}

} // namespace yv::dist
