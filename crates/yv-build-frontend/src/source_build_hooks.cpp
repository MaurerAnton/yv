// Реализация хуков SourceBuild: prepare_metadata_for_build_* и build_wheel/sdist/editable
// (нативный C++ быстрый путь + изолированный PEP 517 запуск).

#include "yv/build_frontend/source_build.hpp"

#include "yv/fs.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <system_error>

namespace yv::build_frontend {

namespace fs = std::filesystem;

namespace {

std::variant<BuildArtifact, BuildFrontendError> finish_build_hook(
    const std::variant<std::string, BuildFrontendError>& payload,
    const fs::path& abs_out_dir,
    const std::string& build_backend,
    const std::string& hook_name,
    bool native_fast_path,
    bool verify_exists) {
    if (auto* err = std::get_if<BuildFrontendError>(&payload)) {
        return *err;
    }
    try {
        auto j = nlohmann::json::parse(std::get<std::string>(payload));
        std::string filename = j.value("filename", "");
        if (filename.empty()) {
            return BuildFrontendError(
                BuildFrontendErrorKind::BackendError,
                "Build backend did not return a filename for `" + hook_name + "`",
                build_backend, hook_name);
        }
        fs::path full = abs_out_dir / filename;
        std::error_code ec;
        if (verify_exists && !fs::exists(full, ec)) {
            auto kind = native_fast_path ? BuildFrontendErrorKind::BackendError
                                         : BuildFrontendErrorKind::MissingArtifact;
            return BuildFrontendError(
                kind,
                "Build backend claimed success but artifact is missing: " + full.string(),
                build_backend, hook_name);
        }
        BuildArtifact art;
        art.path = full;
        art.filename = filename;
        art.directory = abs_out_dir;
        art.backend = build_backend;
        art.native_fast_path = native_fast_path;
        return art;
    } catch (const std::exception& e) {
        return BuildFrontendError(
            BuildFrontendErrorKind::BackendError,
            std::string("Failed to parse build payload: ") + e.what(),
            build_backend, hook_name);
    }
}

} // namespace

// ============================================================
// prepare_metadata_for_build_wheel / editable
// ============================================================

std::variant<BuildArtifact, BuildFrontendError>
SourceBuild::prepare_metadata_for_build_wheel(const fs::path& metadata_dir) {
    if (!is_setup_) {
        return BuildFrontendError(BuildFrontendErrorKind::BackendError,
                                  "SourceBuild::setup() must be called first",
                                  config_.build_backend, "prepare_metadata_for_build_wheel");
    }
    std::error_code ec;
    fs::create_directories(metadata_dir, ec);
    if (ec) {
        return BuildFrontendError(
            BuildFrontendErrorKind::IoError,
            "Failed to create metadata directory: " + metadata_dir.string(),
            config_.build_backend, "prepare_metadata_for_build_wheel");
    }
    const fs::path abs_meta = fs::absolute(metadata_dir, ec);

    if (config_.is_native_backend()) {
        try {
            auto settings = native_settings();
            std::string dir_name = yv::build_backend::prepare_metadata_for_build_wheel(
                source_dir_, abs_meta, settings);
            BuildArtifact art;
            art.path = abs_meta / dir_name;
            art.filename = dir_name;
            art.directory = abs_meta;
            art.backend = config_.build_backend;
            art.native_fast_path = true;
            metadata_directory_ = art.path;
            return art;
        } catch (const std::exception& e) {
            return BuildFrontendError(
                BuildFrontendErrorKind::BackendError,
                std::string("Native prepare_metadata_for_build_wheel failed: ") + e.what(),
                config_.build_backend, "prepare_metadata_for_build_wheel");
        }
    }

    auto payload = run_pep517_hook("prepare_metadata_for_build_wheel",
                                   {abs_meta.string(), ""}, source_dir_);
    if (auto* err = std::get_if<BuildFrontendError>(&payload)) {
        return *err;
    }
    try {
        auto j = nlohmann::json::parse(std::get<std::string>(payload));
        std::string dir_name = j.value("dist_info", "");
        BuildArtifact art;
        art.path = abs_meta / dir_name;
        art.filename = dir_name;
        art.directory = abs_meta;
        art.backend = config_.build_backend;
        art.native_fast_path = false;
        metadata_directory_ = art.path;
        return art;
    } catch (const std::exception& e) {
        return BuildFrontendError(
            BuildFrontendErrorKind::BackendError,
            std::string("Failed to parse prepare_metadata_for_build_wheel result: ") + e.what(),
            config_.build_backend, "prepare_metadata_for_build_wheel");
    }
}

std::variant<BuildArtifact, BuildFrontendError>
SourceBuild::prepare_metadata_for_build_editable(const fs::path& metadata_dir) {
    if (!is_setup_) {
        return BuildFrontendError(BuildFrontendErrorKind::BackendError,
                                  "SourceBuild::setup() must be called first",
                                  config_.build_backend, "prepare_metadata_for_build_editable");
    }
    std::error_code ec;
    fs::create_directories(metadata_dir, ec);
    if (ec) {
        return BuildFrontendError(
            BuildFrontendErrorKind::IoError,
            "Failed to create metadata directory: " + metadata_dir.string(),
            config_.build_backend, "prepare_metadata_for_build_editable");
    }
    const fs::path abs_meta = fs::absolute(metadata_dir, ec);

    if (config_.is_native_backend()) {
        try {
            auto settings = native_settings();
            std::string dir_name = yv::build_backend::prepare_metadata_for_build_editable(
                source_dir_, abs_meta, settings);
            BuildArtifact art;
            art.path = abs_meta / dir_name;
            art.filename = dir_name;
            art.directory = abs_meta;
            art.backend = config_.build_backend;
            art.native_fast_path = true;
            metadata_directory_ = art.path;
            return art;
        } catch (const std::exception& e) {
            return BuildFrontendError(
                BuildFrontendErrorKind::BackendError,
                std::string("Native prepare_metadata_for_build_editable failed: ") + e.what(),
                config_.build_backend, "prepare_metadata_for_build_editable");
        }
    }

    auto payload = run_pep517_hook("prepare_metadata_for_build_editable",
                                   {abs_meta.string(), ""}, source_dir_);
    if (auto* err = std::get_if<BuildFrontendError>(&payload)) {
        return *err;
    }
    try {
        auto j = nlohmann::json::parse(std::get<std::string>(payload));
        std::string dir_name = j.value("dist_info", "");
        BuildArtifact art;
        art.path = abs_meta / dir_name;
        art.filename = dir_name;
        art.directory = abs_meta;
        art.backend = config_.build_backend;
        art.native_fast_path = false;
        metadata_directory_ = art.path;
        return art;
    } catch (const std::exception& e) {
        return BuildFrontendError(
            BuildFrontendErrorKind::BackendError,
            std::string("Failed to parse prepare_metadata_for_build_editable result: ") + e.what(),
            config_.build_backend, "prepare_metadata_for_build_editable");
    }
}

// ============================================================
// build_wheel / build_sdist / build_editable
// ============================================================

std::variant<BuildArtifact, BuildFrontendError>
SourceBuild::build_wheel(const fs::path& wheel_dir) {
    if (!is_setup_) {
        return BuildFrontendError(BuildFrontendErrorKind::BackendError,
                                  "SourceBuild::setup() must be called first",
                                  config_.build_backend, "build_wheel");
    }
    std::error_code ec;
    fs::create_directories(wheel_dir, ec);
    if (ec) {
        return BuildFrontendError(
            BuildFrontendErrorKind::IoError,
            "Failed to create wheel output directory: " + wheel_dir.string(),
            config_.build_backend, "build_wheel");
    }
    const fs::path abs_out = fs::absolute(wheel_dir, ec);

    if (config_.is_native_backend()) {
        try {
            auto settings = native_settings();
            auto meta = metadata_directory_.value_or(fs::path{});
            std::string filename = yv::build_backend::build_wheel(
                source_dir_, abs_out, settings, meta);
            BuildArtifact art;
            art.path = abs_out / filename;
            art.filename = filename;
            art.directory = abs_out;
            art.backend = config_.build_backend;
            art.native_fast_path = true;
            return art;
        } catch (const std::exception& e) {
            return BuildFrontendError(
                BuildFrontendErrorKind::BackendError,
                std::string("Native build_wheel failed: ") + e.what(),
                config_.build_backend, "build_wheel");
        }
    }

    std::string meta_arg = metadata_directory_.has_value() ? metadata_directory_->string() : "";
    auto payload = run_pep517_hook("build_wheel", {meta_arg, abs_out.string()}, source_dir_);
    return finish_build_hook(payload, abs_out, config_.build_backend, "build_wheel", false, true);
}

std::variant<BuildArtifact, BuildFrontendError>
SourceBuild::build_sdist(const fs::path& sdist_dir) {
    if (!is_setup_) {
        return BuildFrontendError(BuildFrontendErrorKind::BackendError,
                                  "SourceBuild::setup() must be called first",
                                  config_.build_backend, "build_sdist");
    }
    std::error_code ec;
    fs::create_directories(sdist_dir, ec);
    if (ec) {
        return BuildFrontendError(
            BuildFrontendErrorKind::IoError,
            "Failed to create sdist output directory: " + sdist_dir.string(),
            config_.build_backend, "build_sdist");
    }
    const fs::path abs_out = fs::absolute(sdist_dir, ec);

    if (config_.is_native_backend()) {
        try {
            auto settings = native_settings();
            std::string filename = yv::build_backend::build_sdist(source_dir_, abs_out, settings);
            BuildArtifact art;
            art.path = abs_out / filename;
            art.filename = filename;
            art.directory = abs_out;
            art.backend = config_.build_backend;
            art.native_fast_path = true;
            return art;
        } catch (const std::exception& e) {
            return BuildFrontendError(
                BuildFrontendErrorKind::BackendError,
                std::string("Native build_sdist failed: ") + e.what(),
                config_.build_backend, "build_sdist");
        }
    }

    auto payload = run_pep517_hook("build_sdist", {"", abs_out.string()}, source_dir_);
    return finish_build_hook(payload, abs_out, config_.build_backend, "build_sdist", false, true);
}

std::variant<BuildArtifact, BuildFrontendError>
SourceBuild::build_editable(const fs::path& wheel_dir) {
    if (!is_setup_) {
        return BuildFrontendError(BuildFrontendErrorKind::BackendError,
                                  "SourceBuild::setup() must be called first",
                                  config_.build_backend, "build_editable");
    }
    std::error_code ec;
    fs::create_directories(wheel_dir, ec);
    if (ec) {
        return BuildFrontendError(
            BuildFrontendErrorKind::IoError,
            "Failed to create editable wheel output directory: " + wheel_dir.string(),
            config_.build_backend, "build_editable");
    }
    const fs::path abs_out = fs::absolute(wheel_dir, ec);

    if (config_.is_native_backend()) {
        try {
            auto settings = native_settings();
            std::string filename = yv::build_backend::build_editable(
                source_dir_, abs_out, settings);
            BuildArtifact art;
            art.path = abs_out / filename;
            art.filename = filename;
            art.directory = abs_out;
            art.backend = config_.build_backend;
            art.native_fast_path = true;
            return art;
        } catch (const std::exception& e) {
            return BuildFrontendError(
                BuildFrontendErrorKind::BackendError,
                std::string("Native build_editable failed: ") + e.what(),
                config_.build_backend, "build_editable");
        }
    }

    std::string meta_arg = metadata_directory_.has_value() ? metadata_directory_->string() : "";
    auto payload = run_pep517_hook("build_editable", {meta_arg, abs_out.string()}, source_dir_);
    return finish_build_hook(payload, abs_out, config_.build_backend, "build_editable", false, true);
}

} // namespace yv::build_frontend
