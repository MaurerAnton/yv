#include "yv/distribution_types/installed.hpp"

#include <fstream>
#include <sstream>

namespace yv::dist {

namespace {

std::optional<std::string> read_small_file(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

} // namespace

// ============================================================
// InstalledRegistryDist / InstalledDirectUrlDist и др.
// ============================================================

std::string InstalledRegistryDist::to_string() const {
    return name + "-" + version.to_string() + " @ " + path.string();
}

bool InstalledDirectUrlDist::is_editable() const noexcept {
    return direct_url.is_local_directory() && direct_url.dir_info.editable;
}

std::string InstalledDirectUrlDist::to_string() const {
    return name + "-" + version.to_string() + " @ " + direct_url.to_url_string();
}

std::string InstalledEggInfoFile::to_string() const {
    return name + "-" + version.to_string() + " (.egg-info)";
}

std::string InstalledEggInfoDirectory::to_string() const {
    return name + "-" + version.to_string() + " (.egg-info dir)";
}

std::string InstalledLegacyEditable::to_string() const {
    return name + "-" + version.to_string() + " (legacy editable)";
}

// ============================================================
// InstalledDist
// ============================================================

InstalledDist InstalledDist::registry(std::string name, yv::Version version,
                                      std::filesystem::path dist_info_path) {
    InstalledDist id;
    id.inner_ = InstalledRegistryDist{std::move(name), std::move(version), std::move(dist_info_path)};
    return id;
}

InstalledDist InstalledDist::direct_url(std::string name, yv::Version version,
                                        std::filesystem::path dist_info_path,
                                        yv::pypi::DirectUrl direct_url) {
    InstalledDist id;
    id.inner_ = InstalledDirectUrlDist{
        std::move(name), std::move(version), std::move(dist_info_path), std::move(direct_url)};
    return id;
}

InstalledDist InstalledDist::egg_info_file(std::string name, yv::Version version,
                                           std::filesystem::path path) {
    InstalledDist id;
    id.inner_ = InstalledEggInfoFile{std::move(name), std::move(version), std::move(path)};
    return id;
}

InstalledDist InstalledDist::egg_info_directory(std::string name, yv::Version version,
                                                std::filesystem::path path) {
    InstalledDist id;
    id.inner_ = InstalledEggInfoDirectory{std::move(name), std::move(version), std::move(path)};
    return id;
}

InstalledDist InstalledDist::legacy_editable(std::string name, yv::Version version,
                                             std::filesystem::path path) {
    InstalledDist id;
    id.inner_ = InstalledLegacyEditable{std::move(name), std::move(version), std::move(path)};
    return id;
}

const std::string& InstalledDist::name() const noexcept {
    return std::visit([](const auto& d) -> const std::string& { return d.name; }, inner_);
}

const yv::Version& InstalledDist::version() const noexcept {
    return std::visit([](const auto& d) -> const yv::Version& { return d.version; }, inner_);
}

const std::filesystem::path& InstalledDist::path() const noexcept {
    return std::visit([](const auto& d) -> const std::filesystem::path& { return d.path; }, inner_);
}

std::optional<yv::pypi::DirectUrl> InstalledDist::direct_url() const {
    if (is_direct_url()) {
        return std::get<InstalledDirectUrlDist>(inner_).direct_url;
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> InstalledDist::dist_info() const {
    if (is_registry()) return std::get<InstalledRegistryDist>(inner_).path;
    if (is_direct_url()) return std::get<InstalledDirectUrlDist>(inner_).path;
    return std::nullopt;
}

std::optional<yv::pypi::CoreMetadata> InstalledDist::read_metadata() const {
    std::filesystem::path meta_path;
    if (is_egg_info_file()) {
        meta_path = path();
    } else if (is_egg_info_directory()) {
        meta_path = path() / "PKG-INFO";
    } else if (is_legacy_editable()) {
        return std::nullopt;
    } else {
        meta_path = path() / "METADATA";
    }
    auto content = read_small_file(meta_path);
    if (!content.has_value()) {
        return std::nullopt;
    }
    return yv::pypi::CoreMetadata::parse(*content);
}

std::optional<std::string> InstalledDist::installer() const {
    if (is_egg_info_file() || is_egg_info_directory() || is_legacy_editable()) {
        return std::nullopt;
    }
    auto content = read_small_file(path() / "INSTALLER");
    if (!content.has_value()) {
        return std::nullopt;
    }
    while (!content->empty() &&
           (content->back() == '\n' || content->back() == '\r' || content->back() == ' ')) {
        content->pop_back();
    }
    return content;
}

bool InstalledDist::is_editable() const {
    if (is_direct_url()) {
        return std::get<InstalledDirectUrlDist>(inner_).is_editable();
    }
    return is_legacy_editable();
}

bool InstalledDist::satisfies_name_and_spec(
    const std::string& req_name,
    const std::optional<yv::VersionSpecifiers>& spec) const {
    auto req_pkg = yv::PackageName::try_parse(req_name);
    auto inst_pkg = yv::PackageName::try_parse(name());
    if (req_pkg.has_value() && inst_pkg.has_value()) {
        if (req_pkg->as_str() != inst_pkg->as_str()) {
            return false;
        }
    } else if (req_name != name()) {
        return false;
    }
    if (spec.has_value() && !spec->is_empty()) {
        return spec->contains(version());
    }
    return true;
}

bool InstalledDist::satisfies(const yv::Requirement& req) const {
    return satisfies_name_and_spec(req.name, req.version_spec);
}

std::string InstalledDist::to_string() const {
    return std::visit([](const auto& d) { return d.to_string(); }, inner_);
}

// ============================================================
// CachedRegistryDist / CachedDirectUrlDist / CachedDist
// ============================================================

std::string CachedRegistryDist::to_string() const {
    return name + "-" + version.to_string() + " @ " + path.string();
}

std::string CachedDirectUrlDist::to_string() const {
    return name + "-" + version.to_string() + " @ " + url;
}

CachedDist::CachedDist(std::string path,
                       CachedDistKind kind,
                       std::chrono::system_clock::time_point cached_at)
    : inner_(kind == CachedDistKind::Registry
                 ? Inner(CachedRegistryDist{"", yv::Version(), std::filesystem::path(path), {}, std::nullopt})
                 : Inner(CachedDirectUrlDist{"", yv::Version(), std::filesystem::path(path), "", false, {}, std::nullopt})),
      legacy_path_(path),
      kind_(kind),
      cached_at_(cached_at),
      has_legacy_timestamp_(true) {}

CachedDist CachedDist::registry(std::string name, yv::Version version,
                                std::filesystem::path path,
                                yv::pypi::Hashes hashes,
                                std::optional<yv::cache_info::CacheInfo> cache_info) {
    CachedDist cd;
    cd.legacy_path_ = path.string();
    cd.kind_ = CachedDistKind::Registry;
    cd.inner_ = CachedRegistryDist{
        std::move(name), std::move(version), std::move(path), std::move(hashes), std::move(cache_info)};
    return cd;
}

CachedDist CachedDist::direct_url(std::string name, yv::Version version,
                                  std::filesystem::path path,
                                  std::string url,
                                  bool editable,
                                  yv::pypi::Hashes hashes,
                                  std::optional<yv::cache_info::CacheInfo> cache_info) {
    CachedDist cd;
    cd.legacy_path_ = path.string();
    cd.kind_ = CachedDistKind::DirectUrl;
    cd.inner_ = CachedDirectUrlDist{
        std::move(name), std::move(version), std::move(path), std::move(url),
        editable, std::move(hashes), std::move(cache_info)};
    return cd;
}

bool CachedDist::is_editable() const noexcept {
    if (is_direct_url()) {
        return std::get<CachedDirectUrlDist>(inner_).editable;
    }
    return false;
}

const std::string& CachedDist::name() const noexcept {
    return std::visit([](const auto& d) -> const std::string& { return d.name; }, inner_);
}

const yv::Version& CachedDist::version() const noexcept {
    return std::visit([](const auto& d) -> const yv::Version& { return d.version; }, inner_);
}

const std::filesystem::path& CachedDist::path_value() const noexcept {
    return std::visit([](const auto& d) -> const std::filesystem::path& { return d.path; }, inner_);
}

const yv::pypi::Hashes& CachedDist::hashes() const noexcept {
    return std::visit([](const auto& d) -> const yv::pypi::Hashes& { return d.hashes; }, inner_);
}

std::optional<yv::cache_info::CacheInfo> CachedDist::cache_info() const {
    return std::visit([](const auto& d) -> std::optional<yv::cache_info::CacheInfo> {
        return d.cache_info;
    }, inner_);
}

const std::string& CachedDist::path() const noexcept {
    if (!legacy_path_.empty() || path_value().empty()) {
        return legacy_path_;
    }
    return legacy_path_;
}

bool CachedDist::is_fresh(std::chrono::seconds max_age) const {
    auto now = std::chrono::system_clock::now();
    return (now - cached_at_) < max_age;
}

std::string CachedDist::to_string() const {
    return std::visit([](const auto& d) { return d.to_string(); }, inner_);
}

// ============================================================
// ResolvedDist
// ============================================================

bool ResolvedDist::is_local() const {
    if (is_installed()) return true;
    return as_installable().is_local();
}

bool ResolvedDist::is_editable() const {
    if (is_installed()) return as_installed().is_editable();
    return as_installable().is_editable();
}

std::optional<std::string> ResolvedDist::name() const {
    if (is_installed()) return as_installed().name();
    return as_installable().name();
}

std::optional<yv::Version> ResolvedDist::version() const {
    if (is_installed()) return as_installed().version();
    return as_installable().version();
}

std::optional<IndexUrl> ResolvedDist::index() const {
    if (is_installed()) return std::nullopt;
    return as_installable().index();
}

DistributionId ResolvedDist::distribution_id(const std::string& package_name) const {
    std::string nm = package_name.empty() ? name().value_or("") : package_name;
    if (is_installed()) {
        const auto& inst = as_installed();
        return DistributionId(PackageId(nm, inst.version().to_string()),
                              ResourceId::from_path(inst.path().string()));
    }
    return as_installable().distribution_id(nm);
}

std::string ResolvedDist::to_string() const {
    if (is_installed()) return as_installed().to_string();
    auto nm = as_installable().name().value_or("");
    auto ver = as_installable().version();
    return nm + "-" + (ver.has_value() ? ver->to_string() : "") + " @ " +
           as_installable().cache_key();
}

} // namespace yv::dist
