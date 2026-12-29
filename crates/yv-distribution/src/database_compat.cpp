// Совместимый API DistributionDatabase: resolve, fetch_registry_metadata,
// fetch_direct_url_metadata, select_best_wheel.

#include "yv/distribution.hpp"
#include "yv/distribution/database.hpp"

#include <algorithm>
#include <mutex>
#include <string_view>

namespace yv::dist {

std::optional<Dist> DistributionDatabase::resolve(
    const std::string& name, const std::optional<std::string>& version_spec) {
    if (!version_spec) return std::nullopt;
    try {
        (void)yv::Version::parse(*version_spec);
    } catch (...) {
        return std::nullopt;
    }
    std::lock_guard<std::mutex> lock(cache_mutex_);
    auto it = registry_cache_.find({name + "@" + *version_spec, ""});
    if (it != registry_cache_.end()) {
        return Dist(BuiltDist::registry(it->second.wheels, it->second.sdist));
    }
    for (const auto& [k, val] : registry_cache_) {
        if (k.first == name + "@" + *version_spec) {
            return Dist(BuiltDist::registry(val.wheels, val.sdist));
        }
    }
    return std::nullopt;
}

std::optional<RegistryBuiltDist> DistributionDatabase::fetch_registry_metadata(
    const std::string& name, const std::string& version, const IndexUrl& index) {
    {
        std::lock_guard<std::mutex> lock(cache_mutex_);
        if (auto it = registry_cache_.find({name + "@" + version, index.canonical_string()});
            it != registry_cache_.end()) {
            return it->second;
        }
    }
    IndexLocations locs(Index(index, false, false, false), {}, {}, false);
    auto files = fetch_package_versions(yv::PackageName(name), locs);
    RegistryBuiltDist dist;
    std::optional<std::shared_ptr<RegistrySourceDist>> sdist;

    for (const auto& f : files) {
        if (f.filename().ends_with(".whl")) {
            auto wf_var = yv::filename::WheelFilename::parse(f.filename());
            if (auto* wf = std::get_if<yv::filename::WheelFilename>(&wf_var)) {
                if (wf->version.to_string() == version) {
                    RegistryBuiltWheel rw;
                    rw.filename = f.filename();
                    rw.file = std::make_shared<File>(f);
                    rw.index = index;
                    rw.parsed_filename = *wf;
                    rw.version = wf->version;
                    dist.wheels.push_back(std::move(rw));
                }
            }
        } else if (auto ext = parse_source_dist_extension(f.filename()); ext.has_value()) {
            auto sf_var = yv::filename::SourceDistFilename::parse(
                f.filename(), to_filename_ext(*ext), yv::PackageName(name));
            if (auto* sf = std::get_if<yv::filename::SourceDistFilename>(&sf_var)) {
                if (sf->version.to_string() == version) {
                    auto rsd = std::make_shared<RegistrySourceDist>();
                    rsd->name = name;
                    rsd->version = version;
                    rsd->file = std::make_shared<File>(f);
                    rsd->ext = *ext;
                    rsd->index = index;
                    sdist = std::move(rsd);
                }
            }
        }
    }

    if (dist.wheels.empty() && !sdist.has_value()) {
        return std::nullopt;
    }

    if (!dist.wheels.empty()) {
        std::stable_sort(dist.wheels.begin(), dist.wheels.end(),
                         [](const RegistryBuiltWheel& a, const RegistryBuiltWheel& b) {
                             const bool a_any = a.filename.find("-any.whl") != std::string::npos;
                             const bool b_any = b.filename.find("-any.whl") != std::string::npos;
                             if (a_any != b_any) return a_any && !b_any;
                             return a.version.value_or(yv::Version()) <
                                    b.version.value_or(yv::Version());
                         });
        dist.best_wheel_index = dist.wheels.size() - 1;
    }
    dist.sdist = std::move(sdist);

    std::lock_guard<std::mutex> lock(cache_mutex_);
    registry_cache_[{name + "@" + version, index.canonical_string()}] = dist;
    return dist;
}

std::optional<DirectUrlBuiltDist> DistributionDatabase::fetch_direct_url_metadata(
    const std::string& url) {
    DirectUrlBuiltDist d;
    d.url = url;
    d.location = url;
    std::string_view sv(url);
    auto slash = sv.rfind('/');
    std::string filename = (slash != std::string_view::npos) ? std::string(sv.substr(slash + 1))
                                                             : std::string(sv);
    if (auto q = filename.find_first_of("?#"); q != std::string::npos) {
        filename.resize(q);
    }
    d.filename = std::move(filename);
    auto wf = yv::filename::WheelFilename::parse(d.filename);
    if (auto* parsed = std::get_if<yv::filename::WheelFilename>(&wf)) {
        d.parsed_filename = *parsed;
    }
    return d;
}

std::optional<RegistryBuiltWheel> DistributionDatabase::select_best_wheel(
    const RegistryBuiltDist& dist, const std::vector<std::string>& platform_tags) {
    for (const auto& wheel : dist.wheels) {
        if (yv::dist::PlatformTags::is_compatible(wheel.filename, platform_tags)) {
            return wheel;
        }
    }
    if (!dist.wheels.empty()) return dist.wheels.front();
    return std::nullopt;
}

} // namespace yv::dist
