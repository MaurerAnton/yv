#include "yv/distribution_types/dist.hpp"

namespace yv::dist {

namespace {

std::optional<yv::filename::WheelFilename> try_parse_wheel(std::string_view filename) {
    if (!filename.ends_with(".whl")) {
        return std::nullopt;
    }
    auto res = yv::filename::WheelFilename::parse(filename);
    if (auto* wf = std::get_if<yv::filename::WheelFilename>(&res)) {
        return *wf;
    }
    return std::nullopt;
}

} // namespace

// ============================================================
// SourceDistExtension helpers
// ============================================================

std::optional<SourceDistExtension> parse_source_dist_extension(std::string_view filename) {
    if (filename.ends_with(".tar.gz"))  return SourceDistExtension::TarGz;
    if (filename.ends_with(".tar.bz2")) return SourceDistExtension::TarBz2;
    if (filename.ends_with(".tar.xz"))  return SourceDistExtension::TarXz;
    if (filename.ends_with(".tar.zst")) return SourceDistExtension::TarZst;
    if (filename.ends_with(".zip"))     return SourceDistExtension::Zip;
    if (filename.ends_with(".tar"))     return SourceDistExtension::Tar;
    return std::nullopt;
}

// ============================================================
// RegistryBuiltWheel
// ============================================================

yv::DisplaySafeUrl RegistryBuiltWheel::url() const {
    if (file && file->url().is_absolute()) {
        return file->url().resolve(index);
    }
    return FileLocation::relative(filename).resolve(index);
}

std::string RegistryBuiltWheel::cache_key() const {
    if (parsed_filename.has_value()) {
        return parsed_filename->cache_key();
    }
    if (auto parsed = try_parse_wheel(filename); parsed.has_value()) {
        return parsed->cache_key();
    }
    return filename;
}

std::string RegistryBuiltWheel::to_string() const {
    return filename + " [" + index.to_string() + "]";
}

// ============================================================
// DirectUrlBuiltDist / PathBuiltDist / GitPathBuiltDist
// ============================================================

yv::DisplaySafeUrl DirectUrlBuiltDist::display_url() const {
    return yv::DisplaySafeUrl::parse_relaxed(url);
}

std::string DirectUrlBuiltDist::cache_key() const {
    if (parsed_filename.has_value()) return parsed_filename->cache_key();
    if (auto p = try_parse_wheel(filename); p.has_value()) return p->cache_key();
    return filename;
}

std::string DirectUrlBuiltDist::to_string() const {
    return filename + " @ " + url;
}

yv::DisplaySafeUrl PathBuiltDist::display_url() const {
    return yv::DisplaySafeUrl::parse_relaxed(url);
}

std::string PathBuiltDist::cache_key() const {
    if (parsed_filename.has_value()) return parsed_filename->cache_key();
    if (auto p = try_parse_wheel(filename); p.has_value()) return p->cache_key();
    return filename;
}

std::string PathBuiltDist::to_string() const {
    return filename + " @ " + install_path;
}

yv::DisplaySafeUrl GitPathBuiltDist::display_url() const {
    return yv::DisplaySafeUrl::parse_relaxed(url);
}

std::string GitPathBuiltDist::cache_key() const {
    if (parsed_filename.has_value()) return parsed_filename->cache_key();
    if (auto p = try_parse_wheel(filename); p.has_value()) return p->cache_key();
    return filename;
}

std::string GitPathBuiltDist::to_string() const {
    return filename + " @ " + install_path;
}

// ============================================================
// BuiltDist
// ============================================================

BuiltDist BuiltDist::registry(std::vector<RegistryBuiltWheel> wheels,
                              std::optional<std::shared_ptr<RegistrySourceDist>> sdist) {
    RegistryBuiltDist r;
    r.wheels = std::move(wheels);
    r.best_wheel_index = 0;
    r.sdist = std::move(sdist);
    BuiltDist bd;
    bd.inner_ = std::move(r);
    return bd;
}

BuiltDist BuiltDist::direct_url(std::string filename, std::string url, std::string location) {
    DirectUrlBuiltDist d;
    d.filename = filename;
    d.url = std::move(url);
    d.location = std::move(location);
    d.parsed_filename = try_parse_wheel(filename);
    BuiltDist bd;
    bd.inner_ = std::move(d);
    return bd;
}

BuiltDist BuiltDist::path(std::string filename, std::string install_path, std::string url) {
    PathBuiltDist p;
    p.filename = filename;
    p.install_path = std::move(install_path);
    p.url = std::move(url);
    p.parsed_filename = try_parse_wheel(filename);
    BuiltDist bd;
    bd.inner_ = std::move(p);
    return bd;
}

BuiltDist BuiltDist::git_path(std::string filename, std::string git_url,
                              std::string install_path, std::string url) {
    GitPathBuiltDist p;
    p.filename = filename;
    p.git_url = std::move(git_url);
    p.install_path = std::move(install_path);
    p.url = std::move(url);
    p.parsed_filename = try_parse_wheel(filename);
    BuiltDist bd;
    bd.inner_ = std::move(p);
    return bd;
}

std::string BuiltDist::filename() const {
    return std::visit([](const auto& d) -> std::string {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, RegistryBuiltDist>) {
            return (!d.wheels.empty() && d.best_wheel_index < d.wheels.size())
                ? d.best_wheel().filename
                : std::string{};
        } else {
            return d.filename;
        }
    }, inner_);
}

std::optional<yv::filename::WheelFilename> BuiltDist::parsed_filename() const {
    auto try_parse_fallback = [](const std::optional<yv::filename::WheelFilename>& cached,
                                 const std::string& raw_filename)
        -> std::optional<yv::filename::WheelFilename> {
        if (cached.has_value()) return cached;
        if (!raw_filename.empty()) {
            auto parsed = yv::filename::WheelFilename::parse(raw_filename);
            if (auto* wf = std::get_if<yv::filename::WheelFilename>(&parsed)) {
                return *wf;
            }
        }
        return std::nullopt;
    };
    if (is_registry()) {
        const auto& r = as_registry();
        if (!r.wheels.empty() && r.best_wheel_index < r.wheels.size()) {
            return try_parse_fallback(r.best_wheel().parsed_filename, r.best_wheel().filename);
        }
        return std::nullopt;
    }
    if (is_direct_url()) {
        return try_parse_fallback(as_direct_url().parsed_filename, as_direct_url().filename);
    }
    if (is_path()) {
        return try_parse_fallback(as_path().parsed_filename, as_path().filename);
    }
    return try_parse_fallback(as_git_path().parsed_filename, as_git_path().filename);
}

std::optional<yv::Version> BuiltDist::version() const {
    if (auto wf = parsed_filename(); wf.has_value()) {
        return wf->version;
    }
    if (is_registry()) {
        const auto& r = as_registry();
        if (!r.wheels.empty() && r.best_wheel_index < r.wheels.size()) {
            return r.best_wheel().version;
        }
    }
    return std::nullopt;
}

yv::DisplaySafeUrl BuiltDist::url() const {
    if (is_registry()) {
        const auto& r = as_registry();
        if (!r.wheels.empty() && r.best_wheel_index < r.wheels.size()) {
            return r.best_wheel().url();
        }
        return yv::DisplaySafeUrl::parse_relaxed("");
    }
    if (is_direct_url()) return as_direct_url().display_url();
    if (is_path()) return as_path().display_url();
    return as_git_path().display_url();
}

std::optional<IndexUrl> BuiltDist::index() const {
    if (is_registry()) {
        const auto& r = as_registry();
        if (!r.wheels.empty() && r.best_wheel_index < r.wheels.size()) {
            return r.best_wheel().index;
        }
        return std::nullopt;
    }
    return std::nullopt;
}

std::string BuiltDist::cache_key() const {
    return std::visit([](const auto& d) -> std::string { return d.cache_key(); }, inner_);
}

DistributionId BuiltDist::distribution_id(const std::string& package_name) const {
    auto ver = version();
    PackageId pkg(package_name, ver.has_value() ? ver->to_string() : std::string());
    return DistributionId(pkg, ResourceId::from_url(url().to_raw_string()));
}

} // namespace yv::dist
