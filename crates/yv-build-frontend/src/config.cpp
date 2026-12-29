// Реализация BuildBackendConfig (парсинг [build-system] по PEP 518) и BuildFrontendError.

#include "yv/build_frontend/config.hpp"

#include <toml.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace yv::build_frontend {

namespace {

std::string read_file_text(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

std::string to_lower_ascii(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool is_native_backend_str(std::string_view backend) {
    std::string lower = to_lower_ascii(backend);
    return lower == "uv_build" || lower == "yv_build" ||
           lower == "uv_build_backend" || lower == "yv_build_backend" ||
           lower.starts_with("uv_build:") || lower.starts_with("yv_build:") ||
           lower.starts_with("uv_build_backend:") || lower.starts_with("yv_build_backend:") ||
           lower.starts_with("uv-build-backend:") || lower.starts_with("yv-build-backend:");
}

} // namespace

// ============================================================
// BuildFrontendError
// ============================================================

std::string BuildFrontendError::format_diagnostic() const {
    std::ostringstream oss;
    oss << what();
    if (!backend.empty()) {
        oss << " (build backend: `" << backend << "`)";
    }
    if (!hook.empty()) {
        oss << " [hook: `" << hook << "`]";
    }
    if (!stderr_text.empty()) {
        oss << "\n--- Build backend stderr ---\n" << stderr_text;
        if (stderr_text.back() != '\n') oss << '\n';
    }
    std::string out = oss.str();
    if (!hints.empty()) {
        for (const auto& h : hints.ordered()) {
            out += "\n  hint: " + h.message;
        }
    }
    return out;
}

// ============================================================
// BuildBackendConfig
// ============================================================

std::string BuildBackendConfig::backend_module() const {
    auto pos = build_backend.find(':');
    if (pos == std::string::npos) return build_backend;
    return build_backend.substr(0, pos);
}

std::string BuildBackendConfig::backend_object() const {
    auto pos = build_backend.find(':');
    if (pos == std::string::npos) return {};
    return build_backend.substr(pos + 1);
}

bool BuildBackendConfig::is_native_backend() const noexcept {
    return is_native_backend_str(build_backend);
}

std::variant<BuildBackendConfig, BuildFrontendError>
BuildBackendConfig::from_pyproject_toml(std::string_view content) {
    BuildBackendConfig cfg;
    cfg.has_pyproject_toml = true;
    cfg.explicit_section = false;
    cfg.build_backend = "setuptools.build_meta:__legacy__";

    try {
        ::toml::table tbl;
        std::istringstream iss{std::string(content)};
        tbl = ::toml::parse(iss);

        auto bs_it = tbl.find("build-system");
        if (bs_it != tbl.end() && bs_it->second.is_table()) {
            cfg.explicit_section = true;
            const auto& bs = bs_it->second.as_table();

            if (auto req_it = bs.find("requires"); req_it != bs.end()) {
                if (!req_it->second.is_array()) {
                    return BuildFrontendError(
                        BuildFrontendErrorKind::InvalidPyproject,
                        "`build-system.requires` must be an array of strings",
                        cfg.build_backend, "config");
                }
                for (const auto& item : req_it->second.as_array()) {
                    if (!item.is_string()) {
                        return BuildFrontendError(
                            BuildFrontendErrorKind::InvalidPyproject,
                            "`build-system.requires` must contain only strings",
                            cfg.build_backend, "config");
                    }
                    const std::string raw = item.as_string().str;
                    cfg.requires_raw.push_back(raw);
                    try {
                        cfg.requires.push_back(yv::Requirement::parse(raw));
                    } catch (const std::exception&) {
                        return BuildFrontendError(
                            BuildFrontendErrorKind::InvalidPyproject,
                            "Invalid PEP 508 requirement in `build-system.requires`: `" + raw + "`",
                            cfg.build_backend, "config");
                    }
                }
            }

            if (auto be_it = bs.find("build-backend"); be_it != bs.end()) {
                if (!be_it->second.is_string()) {
                    return BuildFrontendError(
                        BuildFrontendErrorKind::InvalidPyproject,
                        "`build-system.build-backend` must be a string",
                        cfg.build_backend, "config");
                }
                const std::string be = be_it->second.as_string().str;
                if (be.empty()) {
                    return BuildFrontendError(
                        BuildFrontendErrorKind::InvalidPyproject,
                        "`build-system.build-backend` must not be empty",
                        cfg.build_backend, "config");
                }
                cfg.build_backend = be;
            }

            if (auto bp_it = bs.find("backend-path"); bp_it != bs.end()) {
                if (!bp_it->second.is_array() || bp_it->second.as_array().empty()) {
                    return BuildFrontendError(
                        BuildFrontendErrorKind::InvalidPyproject,
                        "`build-system.backend-path` must be a non-empty array of paths",
                        cfg.build_backend, "config");
                }
                const auto& first = bp_it->second.as_array().front();
                if (!first.is_string()) {
                    return BuildFrontendError(
                        BuildFrontendErrorKind::InvalidPyproject,
                        "`build-system.backend-path` entries must be strings",
                        cfg.build_backend, "config");
                }
                cfg.backend_path = first.as_string().str;
            }
        }
    } catch (const std::exception& e) {
        return BuildFrontendError(
            BuildFrontendErrorKind::InvalidPyproject,
            std::string("Failed to parse pyproject.toml: ") + e.what(),
            cfg.build_backend, "config");
    }

    return cfg;
}

std::variant<BuildBackendConfig, BuildFrontendError>
BuildBackendConfig::from_source_dir(const fs::path& source_dir) {
    fs::path pyproject = source_dir / "pyproject.toml";
    std::error_code ec;
    if (!fs::exists(pyproject, ec)) {
        BuildBackendConfig legacy;
        legacy.has_pyproject_toml = false;
        legacy.explicit_section = false;
        legacy.build_backend = "setuptools.build_meta:__legacy__";
        return legacy;
    }

    std::string content = read_file_text(pyproject);
    auto parsed = from_pyproject_toml(content);
    if (auto* cfg = std::get_if<BuildBackendConfig>(&parsed)) {
        cfg->has_pyproject_toml = true;
        return *cfg;
    }
    return std::get<BuildFrontendError>(parsed);
}

} // namespace yv::build_frontend
