// yv-build: делегирование сборки wheel/sdist/editable в yv::build_backend (чистый C++20)

#include "yv/build.hpp"

#include <exception>
#include <filesystem>

namespace yv::build {

using build_backend::BuildBackendSettings;

namespace {

BuildBackendSettings load_settings_or_default(const std::filesystem::path& source_dir) {
    auto pyproject = source_dir / "pyproject.toml";
    std::error_code ec;
    if (std::filesystem::is_regular_file(pyproject, ec) && !ec) {
        return BuildBackendSettings::from_source_tree(source_dir);
    }
    return BuildBackendSettings{};
}

} // namespace

BuildResult build_wheel(const std::filesystem::path& source_dir,
                        const std::filesystem::path& output_dir) {
    BuildResult res;
    try {
        std::error_code ec;
        std::filesystem::create_directories(output_dir, ec);
        if (ec) {
            res.error = "Failed to create output directory `" + output_dir.string() + "`: " + ec.message();
            return res;
        }
        auto settings = load_settings_or_default(source_dir);
        std::string filename = build_backend::build_wheel(source_dir, output_dir, settings);
        res.wheel_path = (output_dir / filename).string();
        res.success = true;
    } catch (const std::exception& e) {
        res.error = e.what();
        res.success = false;
    }
    return res;
}

BuildResult build_sdist(const std::filesystem::path& source_dir,
                        const std::filesystem::path& output_dir) {
    BuildResult res;
    try {
        std::error_code ec;
        std::filesystem::create_directories(output_dir, ec);
        if (ec) {
            res.error = "Failed to create output directory `" + output_dir.string() + "`: " + ec.message();
            return res;
        }
        auto settings = load_settings_or_default(source_dir);
        std::string filename = build_backend::build_sdist(source_dir, output_dir, settings);
        res.sdist_path = (output_dir / filename).string();
        res.success = true;
    } catch (const std::exception& e) {
        res.error = e.what();
        res.success = false;
    }
    return res;
}

BuildResult build_editable(const std::filesystem::path& source_dir,
                           const std::filesystem::path& output_dir) {
    BuildResult res;
    try {
        std::error_code ec;
        std::filesystem::create_directories(output_dir, ec);
        if (ec) {
            res.error = "Failed to create output directory `" + output_dir.string() + "`: " + ec.message();
            return res;
        }
        auto settings = load_settings_or_default(source_dir);
        std::string filename = build_backend::build_editable(source_dir, output_dir, settings);
        res.wheel_path = (output_dir / filename).string();
        res.success = true;
    } catch (const std::exception& e) {
        res.error = e.what();
        res.success = false;
    }
    return res;
}

BuildResult build_package(const std::filesystem::path& source_dir,
                          const std::filesystem::path& output_dir) {
    BuildResult wheel_res = build_wheel(source_dir, output_dir);
    if (!wheel_res.success) {
        return wheel_res;
    }
    BuildResult sdist_res = build_sdist(source_dir, output_dir);
    if (!sdist_res.success) {
        return sdist_res;
    }
    BuildResult combined;
    combined.success = true;
    combined.wheel_path = std::move(wheel_res.wheel_path);
    combined.sdist_path = std::move(sdist_res.sdist_path);
    return combined;
}

} // namespace yv::build
