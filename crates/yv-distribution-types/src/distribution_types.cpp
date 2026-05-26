#include "yv/distribution_types.hpp"
#include <algorithm>
#include <sstream>
#include <chrono>

namespace yv::dist {

// ============================================================
// File
// ============================================================
File::File(std::string filename, uint64_t size, std::string sha256,
           std::chrono::system_clock::time_point upload_time)
    : filename_(std::move(filename)), size_(size),
      sha256_(std::move(sha256)), upload_time_(upload_time) {}

std::string File::to_string() const {
    std::ostringstream oss;
    oss << filename_ << " (" << size_ << " bytes, sha256=" << sha256_.substr(0,16) << "...)";
    return oss.str();
}

// ============================================================
// IndexUrl
// ============================================================
IndexUrl::IndexUrl(std::string url, Scheme scheme)
    : url_(std::move(url)), scheme_(scheme) {}

IndexUrl IndexUrl::pypi() {
    return IndexUrl("https://pypi.org/simple/", Scheme::Https);
}

IndexUrl IndexUrl::parse(std::string_view s) {
    if (s.starts_with("https://")) return IndexUrl(std::string(s), Scheme::Https);
    if (s.starts_with("http://")) return IndexUrl(std::string(s), Scheme::Http);
    if (s.starts_with("file://")) return IndexUrl(std::string(s), Scheme::File);
    return IndexUrl(std::string(s), Scheme::Https);
}

bool IndexUrl::is_default_pypi() const {
    return url_ == "https://pypi.org/simple/" || url_ == "https://pypi.org/simple";
}

std::string IndexUrl::to_string() const { return url_; }

// ============================================================
// RegistryBuiltWheel
// ============================================================
std::string RegistryBuiltWheel::to_string() const {
    return filename + " [" + index.to_string() + "]";
}

// ============================================================
// BuiltDist
// ============================================================
BuiltDist BuiltDist::registry(std::vector<RegistryBuiltWheel> wheels,
                               std::optional<std::shared_ptr<RegistrySourceDist>> sdist) {
    BuiltDist d;
    d.inner_ = RegistryBuiltDist{std::move(wheels), 0, std::move(sdist)};
    return d;
}

BuiltDist BuiltDist::direct_url(std::string filename, std::string url, std::string location) {
    BuiltDist d;
    d.inner_ = DirectUrlBuiltDist{std::move(filename), std::move(url), std::move(location)};
    return d;
}

BuiltDist BuiltDist::path(std::string filename, std::string install_path, std::string url) {
    BuiltDist d;
    d.inner_ = PathBuiltDist{std::move(filename), std::move(install_path), std::move(url)};
    return d;
}

BuiltDist BuiltDist::git_path(std::string filename, std::string git_url,
                               std::string install_path, std::string url) {
    BuiltDist d;
    d.inner_ = GitPathBuiltDist{std::move(filename), std::move(git_url),
                                 std::move(install_path), std::move(url)};
    return d;
}

// ============================================================
// RegistrySourceDist
// ============================================================
std::string RegistrySourceDist::to_string() const {
    return name + "-" + version + std::string(source_dist_extension_str(ext));
}

// ============================================================
// DirectUrlSourceDist
// ============================================================
std::string DirectUrlSourceDist::to_string() const {
    return name + " @ " + location;
}

// ============================================================
// PathSourceDist
// ============================================================
std::string PathSourceDist::to_string() const {
    return name + " @ " + install_path;
}

// ============================================================
// DirectorySourceDist
// ============================================================
std::string DirectorySourceDist::to_string() const {
    return name + " @ " + install_path + (editable.value_or(false) ? " (editable)" : "");
}

// ============================================================
// DirectUrlBuiltDist
// ============================================================
std::string DirectUrlBuiltDist::to_string() const {
    return filename + " @ " + url;
}

// ============================================================
// SourceDist
// ============================================================
bool SourceDist::is_editable() const {
    return std::visit([](const auto& d) -> bool {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, DirectorySourceDist>) return d.is_editable();
        return false;
    }, inner_);
}

bool SourceDist::is_local() const {
    return is_path() || is_directory();
}

std::optional<std::string> SourceDist::name() const {
    return std::visit([](const auto& d) -> std::optional<std::string> {
        return std::string(d.name);
    }, inner_);
}

std::optional<std::string> SourceDist::version() const {
    return std::visit([](const auto& d) -> std::optional<std::string> {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, PathSourceDist>) return d.version;
        if constexpr (std::is_same_v<T, RegistrySourceDist>) return d.version;
        return std::nullopt;
    }, inner_);
}

std::optional<SourceDistExtension> SourceDist::extension() const {
    return std::visit([](const auto& d) -> std::optional<SourceDistExtension> {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, RegistrySourceDist>) return d.ext;
        if constexpr (std::is_same_v<T, DirectUrlSourceDist>) return d.ext;
        if constexpr (std::is_same_v<T, PathSourceDist>) return d.ext;
        if constexpr (std::is_same_v<T, GitPathSourceDist>) return d.ext;
        return std::nullopt;
    }, inner_);
}

// ============================================================
// Dist
// ============================================================
bool Dist::is_local() const {
    if (is_source()) return as_source().is_local();
    if (is_built() && as_built().is_path()) return true;
    return false;
}

bool Dist::is_editable() const {
    if (is_source()) return as_source().is_editable();
    return false;
}

// ============================================================
// PackageId
// ============================================================
PackageId::PackageId(std::string name, std::string version)
    : name_(std::move(name)), version_(std::move(version)) {}

std::string PackageId::to_string() const {
    return name_ + "-" + version_;
}

// ============================================================
// Resolution
// ============================================================
void Resolution::add_package(PackageId id, Dist dist) {
    packages_.emplace(std::move(id), std::move(dist));
}

bool Resolution::contains(const PackageId& id) const {
    return packages_.find(id) != packages_.end();
}

const Dist& Resolution::get(const PackageId& id) const {
    return packages_.at(id);
}

// ============================================================
// RequiresPython
// ============================================================
RequiresPython::RequiresPython(std::string spec) : spec_(std::move(spec)) {}

bool RequiresPython::is_satisfied_by(const std::string& python_version) const {
    try {
        auto ver = yv::Version::parse(python_version);
        auto spec = yv::VersionSpecifier::parse(spec_);
        return spec.contains(ver);
    } catch (...) {
        return true;  // can't verify, assume compatible
    }
}

// ============================================================
// CachedDist
// ============================================================
CachedDist::CachedDist(std::string path, CachedDistKind kind,
                       std::chrono::system_clock::time_point cached_at)
    : path_(std::move(path)), kind_(kind), cached_at_(cached_at) {}

bool CachedDist::is_fresh(std::chrono::seconds max_age) const {
    auto now = std::chrono::system_clock::now();
    return (now - cached_at_) < max_age;
}

// ============================================================
// ExcludeNewer
// ============================================================
ExcludeNewer::ExcludeNewer(std::chrono::system_clock::time_point cutoff)
    : cutoff_(cutoff), is_set_(true) {}

bool ExcludeNewer::excludes(std::chrono::system_clock::time_point upload_time) const {
    return is_set_ && upload_time > cutoff_;
}

} // namespace yv::dist
