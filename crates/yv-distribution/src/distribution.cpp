#include "yv/distribution.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace yv::dist {

// ============================================================
// DistributionDatabase
// ============================================================
std::optional<Dist> DistributionDatabase::resolve(
    const std::string& name, const std::optional<std::string>& version_spec) {
    if (!version_spec) {
        // No version spec — must be a local path or URL
        return std::nullopt;
    }

    // Try to parse as a version
    try {
        auto ver = yv::Version::parse(*version_spec);
    } catch (...) {
        // Not a version — might be a URL
        return std::nullopt;
    }

    // Look up in cache first
    auto cache_key = name + "@" + *version_spec;
    auto it = metadata_cache_.find(cache_key);
    if (it != metadata_cache_.end()) {
        BuiltDist bd;
        bd.inner() = it->second;
        return Dist(std::move(bd));
    }

    return std::nullopt;
}

std::optional<RegistryBuiltDist> DistributionDatabase::fetch_registry_metadata(
    const std::string& name, const std::string& version, const IndexUrl& index) {
    // In a full implementation, this would make HTTP requests to the registry
    // to get package metadata and available wheels/sdists
    RegistryBuiltDist dist;
    // Construct a simple built wheel entry
    RegistryBuiltWheel wheel;
    wheel.filename = name + "-" + version + "-py3-none-any.whl";
    wheel.file = std::make_shared<File>(wheel.filename, 0, "");
    wheel.index = index;
    dist.wheels.push_back(std::move(wheel));
    return dist;
}

std::optional<DirectUrlBuiltDist> DistributionDatabase::fetch_direct_url_metadata(
    const std::string& url) {
    DirectUrlBuiltDist d;
    d.url = url;
    // Extract filename from URL
    auto pos = url.rfind('/');
    d.filename = (pos != std::string::npos) ? url.substr(pos + 1) : url;
    d.location = url;
    return d;
}

std::optional<RegistryBuiltWheel> DistributionDatabase::select_best_wheel(
    const RegistryBuiltDist& dist, const std::vector<std::string>& platform_tags) {
    // Find the best wheel compatible with the platform
    for (const auto& wheel : dist.wheels) {
        if (PlatformTags::is_compatible(wheel.filename, platform_tags)) {
            return wheel;
        }
    }
    // Fallback: return any wheel
    if (!dist.wheels.empty()) return dist.wheels[0];
    return std::nullopt;
}

// ============================================================
// DistributionDownloader
// ============================================================
std::optional<std::string> DistributionDownloader::download(
    const Dist& dist, const std::string& cache_dir) {
    namespace fs = std::filesystem;
    fs::create_directories(cache_dir);

    if (dist.is_built() && dist.as_built().is_direct_url()) {
        auto& dd = dist.as_built().as_direct_url();
        // In a real implementation, download via HTTP
        auto target = fs::path(cache_dir) / dd.filename;
        std::ofstream out(target);
        out << "# placeholder for " << dd.url;
        return target.string();
    }
    return std::nullopt;
}

std::optional<std::string> DistributionDownloader::build_wheel(
    const SourceDist& sdist, const std::string& output_dir,
    const BuildInfo& build_info) {
    BuildContext ctx;
    std::string src;
    if (auto n = sdist.name()) src = *n;

    if (!ctx.setup(src, output_dir)) return std::nullopt;
    if (!ctx.run_build(build_info)) return std::nullopt;

    return ctx.output_dir();
}

std::optional<std::string> DistributionDownloader::extract_wheel(
    const std::string& wheel_path, const std::string& target_dir) {
    namespace fs = std::filesystem;
    fs::create_directories(target_dir);

    // Use Python's wheel module for extraction
    std::string cmd = "python3 -m wheel unpack " + wheel_path +
                      " --dest " + target_dir + " 2>/dev/null";
    int ret = std::system(cmd.c_str());
    if (ret != 0) {
        // Manual: unzip the wheel
        cmd = "unzip -q -o " + wheel_path + " -d " + target_dir + " 2>/dev/null";
        ret = std::system(cmd.c_str());
    }
    if (ret != 0) return std::nullopt;
    return target_dir;
}

// ============================================================
// PlatformTags
// ============================================================
std::vector<std::string> PlatformTags::current() {
    // Generate platform tags compatible with the current system
    std::vector<std::string> tags;

#ifdef __linux__
    tags.push_back("manylinux_2_17_x86_64");
    tags.push_back("manylinux2014_x86_64");
    tags.push_back("manylinux1_x86_64");
    tags.push_back("linux_x86_64");
#elif defined(__APPLE__)
    tags.push_back("macosx_10_9_x86_64");
    tags.push_back("macosx_10_9_universal2");
#elif defined(_WIN32)
    tags.push_back("win_amd64");
#endif

    // Generic fallbacks
    tags.push_back("py3-none-any");
    tags.push_back("py2.py3-none-any");

    return tags;
}

bool PlatformTags::is_compatible(const std::string& wheel_filename,
                                  const std::vector<std::string>& tags) {
    // Check if any platform tag is contained in the filename
    for (const auto& tag : tags) {
        if (wheel_filename.find(tag) != std::string::npos) return true;
    }
    // Check for "any" wheels
    if (wheel_filename.find("-none-any") != std::string::npos) return true;
    return false;
}

std::vector<std::string> PlatformTags::parse_from_filename(const std::string& filename) {
    std::vector<std::string> tags;
    // Wheel format: name-version-python_tag-abi_tag-platform_tag.whl
    auto dot_pos = filename.rfind(".whl");
    if (dot_pos == std::string::npos) return tags;

    auto base = filename.substr(0, dot_pos);
    // Split by '-', the last 3 segments are tags
    std::vector<std::string> parts;
    std::istringstream iss(base);
    std::string part;
    while (std::getline(iss, part, '-')) parts.push_back(part);

    if (parts.size() >= 3) {
        tags.push_back(parts[parts.size() - 3]);  // python tag
        tags.push_back(parts[parts.size() - 2]);  // abi tag
        tags.push_back(parts[parts.size() - 1]);  // platform tag
    }
    return tags;
}

// ============================================================
// SourceDistResolver
// ============================================================
std::optional<SourceDistExtension> SourceDistResolver::from_filename(
    const std::string& filename) {
    if (filename.ends_with(".tar.gz")) return SourceDistExtension::TarGz;
    if (filename.ends_with(".tgz")) return SourceDistExtension::TarGz;
    if (filename.ends_with(".tar.bz2")) return SourceDistExtension::TarBz2;
    if (filename.ends_with(".tar.xz")) return SourceDistExtension::TarXz;
    if (filename.ends_with(".tar.zst")) return SourceDistExtension::TarZst;
    if (filename.ends_with(".tar")) return SourceDistExtension::Tar;
    if (filename.ends_with(".zip")) return SourceDistExtension::Zip;
    return std::nullopt;
}

std::optional<SourceDistExtension> SourceDistResolver::from_url(const std::string& url) {
    auto pos = url.rfind('/');
    auto filename = (pos != std::string::npos) ? url.substr(pos + 1) : url;
    // Strip query/fragment
    auto qpos = filename.find_first_of("?#");
    if (qpos != std::string::npos) filename = filename.substr(0, qpos);
    return from_filename(filename);
}

// ============================================================
// BuildContext
// ============================================================
bool BuildContext::setup(const std::string& source_dir, const std::string& output_dir) {
    namespace fs = std::filesystem;
    source_dir_ = source_dir;
    output_dir_ = output_dir;
    temp_dir_ = output_dir + "/build-tmp";

    try {
        fs::create_directories(temp_dir_);
        fs::create_directories(output_dir_);
    } catch (const fs::filesystem_error&) {
        return false;
    }
    return true;
}

bool BuildContext::run_build(const BuildInfo& info) {
    // Execute the build backend
    std::string cmd = "cd " + source_dir_ + " && python3 -m build --wheel --outdir " + output_dir_;
    cmd += " 2>&1";
    return std::system(cmd.c_str()) == 0;
}

void BuildContext::cleanup() {
    namespace fs = std::filesystem;
    if (!temp_dir_.empty()) {
        std::error_code ec;
        fs::remove_all(temp_dir_, ec);
    }
}

} // namespace yv::dist
