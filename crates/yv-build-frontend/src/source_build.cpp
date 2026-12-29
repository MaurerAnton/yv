// Реализация SourceBuild: жизненный цикл, нативный C++ быстрый путь (uv_build/yv_build),
// настройка изолированного окружения и хуки get_requires_for_build_*.

#include "yv/build_frontend/source_build.hpp"

#include "yv/cache.hpp"
#include "yv/fs.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace yv::build_frontend {

namespace fs = std::filesystem;

namespace {

bool contains_require(const std::vector<yv::Requirement>& list, const yv::Requirement& cand) {
    for (const auto& r : list) {
        if (r.name == cand.name && r.extras == cand.extras &&
            r.version_spec.has_value() == cand.version_spec.has_value() &&
            (!r.version_spec.has_value() || r.version_spec->to_string() == cand.version_spec->to_string())) {
            return true;
        }
    }
    return false;
}

std::variant<std::vector<yv::Requirement>, BuildFrontendError>
parse_requires_payload(const std::variant<std::string, BuildFrontendError>& payload) {
    if (auto* err = std::get_if<BuildFrontendError>(&payload)) {
        return *err;
    }
    const std::string& json_str = std::get<std::string>(payload);
    try {
        auto j = nlohmann::json::parse(json_str);
        std::vector<yv::Requirement> out;
        if (j.contains("requires") && j["requires"].is_array()) {
            for (const auto& item : j["requires"]) {
                if (!item.is_string()) continue;
                std::string raw = item.get<std::string>();
                try {
                    out.push_back(yv::Requirement::parse(raw));
                } catch (const std::exception&) {
                    return BuildFrontendError(
                        BuildFrontendErrorKind::BackendError,
                        "Backend returned invalid PEP 508 requirement: `" + raw + "`");
                }
            }
        }
        return out;
    } catch (const std::exception& e) {
        return BuildFrontendError(
            BuildFrontendErrorKind::BackendError,
            std::string("Failed to parse get_requires payload: ") + e.what());
    }
}

} // namespace

// ============================================================
// Жизненный цикл SourceBuild
// ============================================================

SourceBuild::~SourceBuild() = default;
SourceBuild::SourceBuild(SourceBuild&&) noexcept = default;
SourceBuild& SourceBuild::operator=(SourceBuild&&) noexcept = default;

// ============================================================
// Вспомогательные методы
// ============================================================

bool SourceBuild::is_native_backend_name(std::string_view backend) {
    std::string lower(backend);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower == "uv_build" || lower == "yv_build" ||
           lower == "uv_build_backend" || lower == "yv_build_backend" ||
           lower.starts_with("uv_build:") || lower.starts_with("yv_build:") ||
           lower.starts_with("uv_build_backend:") || lower.starts_with("yv_build_backend:") ||
           lower.starts_with("uv-build-backend:") || lower.starts_with("yv-build-backend:");
}

std::string SourceBuild::hooks_config_json() const {
    if (options_.config_settings.is_empty()) {
        return {};
    }
    return options_.config_settings.to_json();
}

yv::build_backend::BuildBackendSettings SourceBuild::native_settings() const {
    return yv::build_backend::BuildBackendSettings::from_source_tree(source_dir_);
}

std::optional<BuildFrontendError> SourceBuild::install_dynamic_requires(
    const std::vector<yv::Requirement>& reqs) {
    if (!install_requires_ || reqs.empty() || options_.skip_dependency_check) {
        return std::nullopt;
    }
    InstallBuildRequiresInput input;
    input.python_executable = python_executable_;
    input.build_venv = build_venv_root_;
    input.requirements = reqs;
    std::string err = install_requires_(input);
    if (!err.empty()) {
        return BuildFrontendError(
            BuildFrontendErrorKind::InstallRequiresFailed,
            "Failed to install build requirements: " + err,
            config_.build_backend, "install_requires");
    }
    return std::nullopt;
}

// ============================================================
// setup / setup_with_config
// ============================================================

std::variant<std::monostate, BuildFrontendError> SourceBuild::setup(
    fs::path source_dir,
    BuildFrontendOptions options,
    InstallBuildRequiresFn install_requires,
    std::optional<BuildBackendConfig> config_override) {
    BuildBackendConfig cfg;
    if (config_override.has_value()) {
        cfg = std::move(*config_override);
    } else {
        auto cfg_var = BuildBackendConfig::from_source_dir(source_dir);
        if (auto* err = std::get_if<BuildFrontendError>(&cfg_var)) {
            return *err;
        }
        cfg = std::move(std::get<BuildBackendConfig>(cfg_var));
    }
    return setup_with_config(std::move(source_dir), std::move(cfg),
                             std::move(options), std::move(install_requires));
}

std::variant<std::monostate, BuildFrontendError> SourceBuild::setup_with_config(
    fs::path source_dir,
    BuildBackendConfig config,
    BuildFrontendOptions options,
    InstallBuildRequiresFn install_requires) {
    std::error_code ec;
    if (!fs::exists(source_dir, ec) || !fs::is_directory(source_dir, ec)) {
        return BuildFrontendError(
            BuildFrontendErrorKind::IoError,
            "Source directory does not exist: " + source_dir.string(),
            config.build_backend, "setup");
    }

    source_dir_ = fs::absolute(source_dir, ec);
    if (ec) source_dir_ = source_dir;
    config_ = std::move(config);
    options_ = std::move(options);
    install_requires_ = std::move(install_requires);
    metadata_directory_.reset();
    build_venv_.reset();
    build_venv_root_.reset();

    // --- Быстрый нативный C++ путь: никакого Python/виртуального окружения! ---
    if (config_.is_native_backend()) {
        python_executable_ = fs::path(options_.python_executable);
        is_setup_ = true;
        return std::monostate{};
    }

    // --- Внешний PEP 517 бэкенд ---
    if (options_.no_build_isolation) {
        python_executable_ = fs::path(options_.python_executable);
    } else {
        fs::path venv_dir;
        if (options_.cache_dir.has_value()) {
            yv::cache::Cache cache_builder_temp(*options_.cache_dir);
            venv_dir = cache_builder_temp.bucket(yv::cache::CacheBucket::Builds) /
                       "yv-build-venv";
            fs::remove_all(venv_dir, ec);
            fs::create_directories(venv_dir.parent_path(), ec);
        } else {
            venv_dir = fs::temp_directory_path() /
                       ("yv-build-venv-" + std::to_string(static_cast<unsigned long long>(
                                               std::hash<std::string>{}(source_dir_.string()))));
            fs::remove_all(venv_dir, ec);
        }

        yv::virtualenv::VenvCreateOptions venv_opts;
        venv_opts.location = venv_dir;
        venv_opts.python_executable = fs::path(options_.python_executable);
        venv_opts.clear = true;
        venv_opts.seed = yv::virtualenv::Seed::Disabled;

        try {
            build_venv_ = yv::virtualenv::VirtualEnvironment::create(venv_opts);
            build_venv_root_ = build_venv_->root();
            python_executable_ = build_venv_->python_executable();
        } catch (const std::exception& e) {
            return BuildFrontendError(
                BuildFrontendErrorKind::VirtualenvFailed,
                std::string("Failed to create isolated build environment: ") + e.what(),
                config_.build_backend, "setup");
        }
    }

    if (!config_.requires_.empty() && !options_.skip_dependency_check && install_requires_) {
        if (auto err = install_dynamic_requires(config_.requires_)) {
            return *err;
        }
    }

    is_setup_ = true;
    return std::monostate{};
}

// ============================================================
// get_requires_for_build_*
// ============================================================

std::variant<std::vector<yv::Requirement>, BuildFrontendError>
SourceBuild::get_requires_for_build_wheel() {
    if (!is_setup_) {
        return BuildFrontendError(BuildFrontendErrorKind::BackendError,
                                  "SourceBuild::setup() must be called first",
                                  config_.build_backend, "get_requires_for_build_wheel");
    }
    if (config_.is_native_backend()) {
        return std::vector<yv::Requirement>{};
    }
    auto res = parse_requires_payload(
        run_pep517_hook("get_requires_for_build_wheel", {"", ""}, source_dir_));
    if (auto* reqs = std::get_if<std::vector<yv::Requirement>>(&res)) {
        std::vector<yv::Requirement> extra;
        for (const auto& r : *reqs) {
            if (!contains_require(config_.requires_, r)) extra.push_back(r);
        }
        if (auto err = install_dynamic_requires(extra)) {
            return *err;
        }
    }
    return res;
}

std::variant<std::vector<yv::Requirement>, BuildFrontendError>
SourceBuild::get_requires_for_build_sdist() {
    if (!is_setup_) {
        return BuildFrontendError(BuildFrontendErrorKind::BackendError,
                                  "SourceBuild::setup() must be called first",
                                  config_.build_backend, "get_requires_for_build_sdist");
    }
    if (config_.is_native_backend()) {
        return std::vector<yv::Requirement>{};
    }
    auto res = parse_requires_payload(
        run_pep517_hook("get_requires_for_build_sdist", {"", ""}, source_dir_));
    if (auto* reqs = std::get_if<std::vector<yv::Requirement>>(&res)) {
        std::vector<yv::Requirement> extra;
        for (const auto& r : *reqs) {
            if (!contains_require(config_.requires_, r)) extra.push_back(r);
        }
        if (auto err = install_dynamic_requires(extra)) {
            return *err;
        }
    }
    return res;
}

std::variant<std::vector<yv::Requirement>, BuildFrontendError>
SourceBuild::get_requires_for_build_editable() {
    if (!is_setup_) {
        return BuildFrontendError(BuildFrontendErrorKind::BackendError,
                                  "SourceBuild::setup() must be called first",
                                  config_.build_backend, "get_requires_for_build_editable");
    }
    if (config_.is_native_backend()) {
        return std::vector<yv::Requirement>{};
    }
    auto res = parse_requires_payload(
        run_pep517_hook("get_requires_for_build_editable", {"", ""}, source_dir_));
    if (auto* reqs = std::get_if<std::vector<yv::Requirement>>(&res)) {
        std::vector<yv::Requirement> extra;
        for (const auto& r : *reqs) {
            if (!contains_require(config_.requires_, r)) extra.push_back(r);
        }
        if (auto err = install_dynamic_requires(extra)) {
            return *err;
        }
    }
    return res;
}

} // namespace yv::build_frontend
