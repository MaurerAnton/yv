// Реализация BuildSystemSpec (разбор [build-system] из pyproject.toml) и
// быстрого статического чтения метаданных PEP 517 / PEP 621 / PKG-INFO.

#include "yv/distribution/source_dist.hpp"

#include "yv/fs.hpp"

#include <toml.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace yv::dist {

namespace fs = std::filesystem;

namespace {

std::string read_text_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

bool is_native_backend_name(std::string_view backend) {
    std::string lower(backend);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower == "uv_build" || lower == "yv_build" ||
           lower == "uv_build_backend" || lower == "yv_build_backend" ||
           lower.starts_with("uv_build:") || lower.starts_with("yv_build:") ||
           lower.starts_with("uv_build_backend:") || lower.starts_with("yv_build_backend:") ||
           lower.starts_with("uv-build-backend:") || lower.starts_with("yv-build-backend:");
}

} // namespace

// ============================================================
// BuildSystemSpec
// ============================================================

bool BuildSystemSpec::is_native_backend() const noexcept {
    return is_native_backend_name(build_backend);
}

std::variant<BuildSystemSpec, std::string> BuildSystemSpec::parse_pyproject(std::string_view content) {
    BuildSystemSpec spec;
    spec.explicit_section = false;
    spec.has_pyproject_toml = true;
    spec.build_backend = "setuptools.build_meta:__legacy__";

    try {
        ::toml::value doc = ::toml::parse_str(std::string(content));
        const auto& tbl = doc.as_table();
        auto it = tbl.find("build-system");
        if (it != tbl.end() && it->second.is_table()) {
            spec.explicit_section = true;
            const auto& bs = it->second.as_table();
            if (auto req_it = bs.find("requires"); req_it != bs.end()) {
                if (!req_it->second.is_array()) {
                    return std::string("Expected array of strings for `build-system.requires`");
                }
                for (const auto& item : req_it->second.as_array()) {
                    if (!item.is_string()) {
                        return std::string("Expected string in `build-system.requires`");
                    }
                    const std::string raw = item.as_string();
                    spec.requires_raw.push_back(raw);
                    try {
                        spec.requires_.push_back(yv::Requirement::parse(raw));
                    } catch (const std::exception&) {
                        return "Invalid PEP 508 requirement in build-system.requires: " + raw;
                    }
                }
            }
            if (auto be_it = bs.find("build-backend"); be_it != bs.end()) {
                if (!be_it->second.is_string()) {
                    return std::string("Expected string for `build-system.build-backend`");
                }
                spec.build_backend = be_it->second.as_string();
            }
            if (auto bp_it = bs.find("backend-path"); bp_it != bs.end()) {
                if (bp_it->second.is_array() && !bp_it->second.as_array().empty()) {
                    const auto& first = bp_it->second.as_array().front();
                    if (first.is_string()) {
                        spec.backend_path = first.as_string();
                    }
                }
            }
        }
    } catch (const std::exception& e) {
        return std::string("Failed to parse pyproject.toml: ") + e.what();
    }
    return spec;
}

BuildSystemSpec BuildSystemSpec::from_source_dir(const fs::path& source_dir) {
    fs::path pyproject = source_dir / "pyproject.toml";
    std::error_code ec;
    if (!fs::exists(pyproject, ec)) {
        BuildSystemSpec legacy;
        legacy.has_pyproject_toml = false;
        legacy.explicit_section = false;
        legacy.build_backend = "setuptools.build_meta:__legacy__";
        return legacy;
    }
    std::string content = read_text_file(pyproject);
    auto parsed = parse_pyproject(content);
    if (auto* spec = std::get_if<BuildSystemSpec>(&parsed)) {
        return *spec;
    }
    BuildSystemSpec fallback;
    fallback.has_pyproject_toml = true;
    return fallback;
}

// ============================================================
// Статическое чтение метаданных
// ============================================================

BuildSystemSpec SourceDistBuilder::inspect_build_system(const fs::path& source_dir) {
    return BuildSystemSpec::from_source_dir(source_dir);
}

std::optional<StaticMetadataResult> SourceDistBuilder::try_static_metadata_from_text(
    std::string_view text, bool is_pkg_info) {
    StaticMetadataResult res;
    if (is_pkg_info) {
        try {
            res.core = yv::pypi::CoreMetadata::parse(text);
            if (res.core.name.empty() || res.core.version.empty()) return std::nullopt;
            res.resolution = yv::pypi::ResolutionMetadata::parse_metadata(text);
            res.from_pkg_info = true;
            res.has_dynamic_deps = res.resolution.dynamic;
            return res;
        } catch (...) {
            return std::nullopt;
        }
    }

    // Разбор pyproject.toml: если поле `dependencies` (или `optional-dependencies`)
    // помечено как dynamic в [project], статический быстрый путь неприменим.
    try {
        ::toml::value doc = ::toml::parse_str(std::string(text));
        const auto& tbl = doc.as_table();
        auto proj_it = tbl.find("project");
        if (proj_it == tbl.end() || !proj_it->second.is_table()) {
            return std::nullopt;
        }
        const auto& proj = proj_it->second.as_table();
        auto name_it = proj.find("name");
        auto ver_it = proj.find("version");
        if (name_it == proj.end() || !name_it->second.is_string()) return std::nullopt;
        if (ver_it == proj.end() || !ver_it->second.is_string()) return std::nullopt;

        if (auto dyn_it = proj.find("dynamic"); dyn_it != proj.end() && dyn_it->second.is_array()) {
            for (const auto& item : dyn_it->second.as_array()) {
                if (item.is_string()) {
                    const std::string f = item.as_string();
                    if (f == "dependencies" || f == "optional-dependencies") {
                        res.has_dynamic_deps = true;
                        return res;
                    }
                }
            }
        }

        auto pymeta = yv::build_backend::PyProjectMetadata::from_pyproject_toml(text);
        res.core = yv::pypi::CoreMetadata::parse(pymeta.to_core_metadata_string());
        res.resolution = yv::pypi::ResolutionMetadata::from_core_metadata(res.core);
        res.from_pkg_info = false;
        res.has_dynamic_deps = res.resolution.dynamic;
        return res;
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<StaticMetadataResult> SourceDistBuilder::try_static_metadata(
    const fs::path& source_dir) {
    // 1. Если есть PKG-INFO (внутри sdist) — используем его как быстрый путь.
    fs::path pkg_info = source_dir / "PKG-INFO";
    std::error_code ec;
    if (fs::exists(pkg_info, ec) && fs::is_regular_file(pkg_info, ec)) {
        auto result = try_static_metadata_from_text(read_text_file(pkg_info), true);
        if (result && !result->has_dynamic_deps) {
            return result;
        }
    }

    // 2. Если pyproject.toml содержит статическую секцию [project] — извлекаем оттуда.
    fs::path pyproject = source_dir / "pyproject.toml";
    if (fs::exists(pyproject, ec) && fs::is_regular_file(pyproject, ec)) {
        auto result = try_static_metadata_from_text(read_text_file(pyproject), false);
        if (result && !result->has_dynamic_deps) {
            return result;
        }
    }
    return std::nullopt;
}

} // namespace yv::dist
