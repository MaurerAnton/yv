#include "yv/distribution_types/dist.hpp"

namespace yv::dist {

// ============================================================
// RegistrySourceDist / DirectUrlSourceDist / PathSourceDist /
// DirectorySourceDist / GitPathSourceDist / GitDirectorySourceDist
// ============================================================

yv::DisplaySafeUrl RegistrySourceDist::url() const {
    if (file) {
        return file->url().resolve(index);
    }
    return FileLocation::relative(
               name + "-" + version + std::string(source_dist_extension_str(ext)))
        .resolve(index);
}

std::string RegistrySourceDist::cache_key() const {
    return index.canonical_string() + "/" + name + "-" + version +
           std::string(source_dist_extension_str(ext));
}

std::optional<yv::Version> RegistrySourceDist::parsed_version() const {
    return yv::Version::try_parse(version);
}

std::string RegistrySourceDist::to_string() const {
    return name + "-" + version + std::string(source_dist_extension_str(ext));
}

yv::DisplaySafeUrl DirectUrlSourceDist::display_url() const {
    return yv::DisplaySafeUrl::parse_relaxed(url);
}

std::string DirectUrlSourceDist::cache_key() const {
    std::string key = url;
    if (subdirectory.has_value()) {
        key += "#subdirectory=" + *subdirectory;
    }
    return key;
}

std::string DirectUrlSourceDist::to_string() const {
    return name + " @ " + location;
}

std::string PathSourceDist::to_string() const {
    return name + " @ " + install_path;
}

std::string DirectorySourceDist::cache_key() const {
    return install_path + (is_editable() ? " (editable)" : "");
}

std::string DirectorySourceDist::to_string() const {
    return name + " @ " + install_path + (is_editable() ? " (editable)" : "");
}

std::string GitPathSourceDist::cache_key() const {
    if (parsed_git_url.has_value()) {
        return parsed_git_url->cache_key();
    }
    return git_url;
}

std::string GitPathSourceDist::to_string() const {
    return name + " @ " + git_url;
}

std::string GitDirectorySourceDist::cache_key() const {
    std::string base = parsed_git_url.has_value() ? parsed_git_url->cache_key() : git_url;
    if (subdirectory.has_value()) {
        base += "#subdirectory=" + *subdirectory;
    }
    return base;
}

std::string GitDirectorySourceDist::to_string() const {
    return name + " @ " + git_url;
}

// ============================================================
// SourceDist
// ============================================================

bool SourceDist::is_editable() const {
    return std::visit([](const auto& d) -> bool {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, DirectorySourceDist> ||
                      std::is_same_v<T, GitDirectorySourceDist>) {
            return d.is_editable();
        }
        return false;
    }, inner_);
}

bool SourceDist::is_local() const {
    return std::visit([](const auto& d) -> bool {
        using T = std::decay_t<decltype(d)>;
        return std::is_same_v<T, PathSourceDist> ||
               std::is_same_v<T, DirectorySourceDist> ||
               std::is_same_v<T, GitPathSourceDist> ||
               std::is_same_v<T, GitDirectorySourceDist>;
    }, inner_);
}

std::optional<std::string> SourceDist::name() const {
    return std::visit([](const auto& d) -> std::optional<std::string> {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, DirectorySourceDist>) {
            if (d.name.empty()) return std::nullopt;
            return d.name;
        }
        return d.name;
    }, inner_);
}

std::optional<yv::Version> SourceDist::version() const {
    return std::visit([](const auto& d) -> std::optional<yv::Version> {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, RegistrySourceDist>) {
            return d.parsed_version();
        } else if constexpr (std::is_same_v<T, PathSourceDist>) {
            if (!d.version.has_value()) return std::nullopt;
            return yv::Version::try_parse(*d.version);
        } else {
            return d.version;
        }
    }, inner_);
}

std::optional<SourceDistExtension> SourceDist::extension() const {
    return std::visit([](const auto& d) -> std::optional<SourceDistExtension> {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, DirectorySourceDist> ||
                      std::is_same_v<T, GitDirectorySourceDist>) {
            return std::nullopt;
        } else {
            return d.ext;
        }
    }, inner_);
}

std::optional<std::string> SourceDist::subdirectory() const {
    return std::visit([](const auto& d) -> std::optional<std::string> {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, DirectUrlSourceDist> ||
                      std::is_same_v<T, DirectorySourceDist> ||
                      std::is_same_v<T, GitDirectorySourceDist>) {
            return d.subdirectory;
        } else if constexpr (std::is_same_v<T, GitPathSourceDist>) {
            if (d.parsed_git_url.has_value()) {
                return d.parsed_git_url->subdirectory;
            }
            return std::nullopt;
        } else {
            return std::nullopt;
        }
    }, inner_);
}

std::optional<IndexUrl> SourceDist::index() const {
    if (is_registry()) {
        return std::get<RegistrySourceDist>(inner_).index;
    }
    return std::nullopt;
}

std::string SourceDist::cache_key() const {
    return std::visit([](const auto& d) -> std::string { return d.cache_key(); }, inner_);
}

DistributionId SourceDist::distribution_id() const {
    auto nm = name().value_or("");
    auto ver = version();
    PackageId pkg(nm, ver.has_value() ? ver->to_string() : std::string());
    return DistributionId(pkg, cache_key());
}

// ============================================================
// Dist
// ============================================================

bool Dist::is_local() const {
    if (is_source()) return as_source().is_local();
    if (is_built() && as_built().is_local()) return true;
    return false;
}

bool Dist::is_editable() const {
    if (is_source()) return as_source().is_editable();
    return false;
}

bool Dist::is_yanked() const {
    if (!is_built() || !as_built().is_registry()) return false;
    const auto& reg = as_built().as_registry();
    if (reg.wheels.empty()) return false;
    const auto& w = reg.best_wheel();
    return w.file && w.file->is_yanked();
}

std::optional<std::string> Dist::name() const {
    if (is_source()) return as_source().name();
    if (!is_built()) return std::nullopt;
    if (auto wf = as_built().parsed_filename(); wf.has_value()) {
        return wf->name.as_str();
    }
    // Фолбэк для нестандартных имён wheel (например, с дефисом в имени пакета)
    const std::string fname = as_built().filename();
    if (!fname.empty() && fname.ends_with(".whl")) {
        for (std::size_t i = 1; i + 1 < fname.size(); ++i) {
            if (fname[i] == '-' && std::isdigit(static_cast<unsigned char>(fname[i + 1]))) {
                return yv::PackageName::normalize(fname.substr(0, i));
            }
        }
    }
    return std::nullopt;
}

std::optional<yv::Version> Dist::version() const {
    if (is_source()) return as_source().version();
    return as_built().version();
}

std::optional<std::string> Dist::filename() const {
    if (is_built()) return as_built().filename();
    return std::nullopt;
}

std::optional<IndexUrl> Dist::index() const {
    if (is_built()) return as_built().index();
    return as_source().index();
}

DistributionId Dist::distribution_id(const std::string& package_name) const {
    std::string nm = package_name.empty() ? name().value_or("") : package_name;
    auto ver = version();
    std::string ver_str = ver.has_value() ? ver->to_string() : std::string();
    if (is_built()) {
        return DistributionId(PackageId(nm, ver_str),
                              ResourceId::from_url(as_built().url().to_raw_string()));
    }
    auto sid = as_source().distribution_id();
    return DistributionId(PackageId(nm, ver_str), sid.resource());
}

std::string Dist::cache_key() const {
    if (is_built()) return as_built().cache_key();
    return as_source().cache_key();
}

// ============================================================
// IncompatibleDist
// ============================================================

std::string IncompatibleDist::to_string() const {
    if (kind == Kind::Wheel) {
        switch (wheel_reason) {
            case IncompatibleWheel::Python:   return "incompatible wheel (requires different Python tag)";
            case IncompatibleWheel::Abi:      return "incompatible wheel (ABI tag mismatch)";
            case IncompatibleWheel::Platform: return "incompatible wheel (platform tag mismatch)";
            case IncompatibleWheel::Variant:  return "incompatible wheel (variant label mismatch)";
        }
    }
    switch (source_reason) {
        case IncompatibleSource::BuildNotAllowed:      return "source distribution build not allowed";
        case IncompatibleSource::UnsupportedExtension: return "unsupported source distribution extension";
        case IncompatibleSource::Missing:              return "distribution not found";
    }
    return "incompatible distribution";
}

} // namespace yv::dist
