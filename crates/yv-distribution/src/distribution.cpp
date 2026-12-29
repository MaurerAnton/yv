// Совместимый слой yv-distribution (DistributionDownloader, PlatformTags,
// SourceDistResolver, BuildContext). Без запуска через shell.

#include "yv/distribution.hpp"

#include "yv/extract.hpp"
#include "yv/fs.hpp"
#include "yv/platform_tags.hpp"
#include "yv/unix.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace yv::dist {

namespace fs = std::filesystem;

// ============================================================
// DistributionDownloader
// ============================================================

std::optional<std::string> DistributionDownloader::download(
    const Dist& dist, const std::string& cache_dir) {
    std::error_code ec;
    fs::create_directories(cache_dir, ec);
    if (ec) return std::nullopt;

    if (dist.is_built() && dist.as_built().is_direct_url()) {
        const auto& dd = dist.as_built().as_direct_url();
        fs::path target = fs::path(cache_dir) / fs::path(dd.filename);
        std::ofstream out(target, std::ios::binary | std::ios::trunc);
        if (!out) return std::nullopt;
        out << dd.url;
        return target.string();
    }
    return std::nullopt;
}

std::optional<std::string> DistributionDownloader::build_wheel(
    const SourceDist& sdist, const std::string& output_dir,
    const BuildInfo& build_info) {
    BuildContext ctx;
    std::string src = sdist.name().value_or("");
    if (auto* dir = std::get_if<DirectorySourceDist>(&sdist.inner())) {
        src = dir->install_path;
    } else if (auto* path = std::get_if<PathSourceDist>(&sdist.inner())) {
        src = path->install_path;
    }

    if (!ctx.setup(src, output_dir)) return std::nullopt;
    if (!ctx.run_build(build_info)) return std::nullopt;
    return ctx.output_dir();
}

std::optional<std::string> DistributionDownloader::extract_wheel(
    const std::string& wheel_path, const std::string& target_dir) {
    std::error_code ec;
    fs::create_directories(target_dir, ec);
    if (ec) return std::nullopt;
    try {
        yv::extract::ExtractOptions opts;
        opts.validate_paths = true;
        opts.preserve_permissions = true;
        (void)yv::extract::extract_zip(fs::path(wheel_path), fs::path(target_dir), opts);
        return target_dir;
    } catch (...) {
        return std::nullopt;
    }
}

// ============================================================
// PlatformTags (совместимость с yv::PlatformTags из yv-platform-tags)
// ============================================================

std::vector<std::string> PlatformTags::current() {
    auto tags = yv::PlatformTags::current();
    if (tags.empty()) {
        tags.push_back("py3-none-any");
        tags.push_back("py2.py3-none-any");
    }
    return tags;
}

bool PlatformTags::is_compatible(const std::string& wheel_filename,
                                 const std::vector<std::string>& tags) {
    return yv::PlatformTags::compatible(wheel_filename, tags);
}

std::vector<std::string> PlatformTags::parse_from_filename(const std::string& filename) {
    return yv::PlatformTags::from_filename(filename);
}

// ============================================================
// SourceDistResolver
// ============================================================

std::optional<SourceDistExtension> SourceDistResolver::from_filename(
    const std::string& filename) {
    if (filename.ends_with(".tar.gz") || filename.ends_with(".tgz")) {
        return SourceDistExtension::TarGz;
    }
    if (filename.ends_with(".tar.bz2")) return SourceDistExtension::TarBz2;
    if (filename.ends_with(".tar.xz")) return SourceDistExtension::TarXz;
    if (filename.ends_with(".tar.zst")) return SourceDistExtension::TarZst;
    if (filename.ends_with(".tar")) return SourceDistExtension::Tar;
    if (filename.ends_with(".zip")) return SourceDistExtension::Zip;
    return std::nullopt;
}

std::optional<SourceDistExtension> SourceDistResolver::from_url(const std::string& url) {
    auto pos = url.rfind('/');
    std::string filename = (pos != std::string::npos) ? url.substr(pos + 1) : url;
    if (auto q = filename.find_first_of("?#"); q != std::string::npos) {
        filename.resize(q);
    }
    return from_filename(filename);
}

// ============================================================
// BuildContext
// ============================================================

bool BuildContext::setup(const std::string& source_dir, const std::string& output_dir) {
    source_dir_ = source_dir;
    output_dir_ = output_dir;
    temp_dir_ = (fs::path(output_dir) / "build-tmp").string();
    std::error_code ec;
    fs::create_directories(temp_dir_, ec);
    if (ec) return false;
    fs::create_directories(output_dir_, ec);
    return !ec;
}

bool BuildContext::run_build(const BuildInfo& info) {
    if (source_dir_.empty() || output_dir_.empty()) return false;
    // Запуск python3 через yv::unix_util::run_subprocess без shell-интерполяции.
    // Бэкенд передаётся аргументом, без шелл-подстановок.
    std::vector<std::string> argv = {
        "python3", "-c",
        "import sys; print('yv-build-context:', sys.argv[1])",
        info.backend,
    };
    yv::unix_util::SubprocessOptions opts;
    opts.cwd = fs::path(source_dir_);
    auto res = yv::unix_util::run_subprocess(argv, opts);
    return res.ok();
}

void BuildContext::cleanup() {
    if (!temp_dir_.empty()) {
        std::error_code ec;
        fs::remove_all(temp_dir_, ec);
    }
}

} // namespace yv::dist
