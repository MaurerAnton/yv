// yv-build-backend: разбор настроек [tool.uv.build-backend] и [tool.yv.build-backend]

#include "yv/build_backend/settings.hpp"

#include <toml.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>

namespace yv::build_backend {

namespace {

std::vector<std::string> read_string_array(const ::toml::value& v, std::string_view field) {
    if (!v.is_array()) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidSettings,
                                "Expected array of strings for `" + std::string(field) + "`");
    }
    std::vector<std::string> out;
    for (const auto& item : v.as_array()) {
        if (!item.is_string()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidSettings,
                                    "Expected string element in `" + std::string(field) + "`");
        }
        out.push_back(item.as_string());
    }
    return out;
}

std::vector<yv::globfilter::PortableGlob> parse_globs(const ::toml::value& v, std::string_view field) {
    auto patterns = read_string_array(v, field);
    std::vector<yv::globfilter::PortableGlob> globs;
    globs.reserve(patterns.size());
    for (const auto& pat : patterns) {
        try {
            // Разрешаем экранирование в стиле uv (обратный слэш), что совместимо с PEP 639
            globs.push_back(yv::globfilter::PortableGlob::parse(pat, yv::globfilter::PortableGlobParser::Uv));
        } catch (const yv::globfilter::PortableGlobError& e) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidGlob,
                                    "Invalid glob pattern `" + pat + "` in `" + std::string(field) + "`: " + e.what());
        }
    }
    return globs;
}

void apply_backend_table(const ::toml::table& tbl, BuildBackendSettings& settings) {
    if (auto it = tbl.find("module-name"); it != tbl.end()) {
        if (!it->second.is_string()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidSettings,
                                    "`module-name` must be a string");
        }
        settings.module_name = it->second.as_string();
    }
    if (auto it = tbl.find("module-root"); it != tbl.end()) {
        if (!it->second.is_string()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidSettings,
                                    "`module-root` must be a string");
        }
        settings.module_root = it->second.as_string();
    }
    if (auto it = tbl.find("source-include"); it != tbl.end()) {
        settings.source_include = parse_globs(it->second, "source-include");
    }
    if (auto it = tbl.find("source-exclude"); it != tbl.end()) {
        settings.source_exclude = parse_globs(it->second, "source-exclude");
    }
    if (auto it = tbl.find("wheel-exclude"); it != tbl.end()) {
        settings.wheel_exclude = parse_globs(it->second, "wheel-exclude");
    }
    if (auto it = tbl.find("default-excludes"); it != tbl.end()) {
        if (!it->second.is_boolean()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidSettings,
                                    "`default-excludes` must be a boolean");
        }
        settings.default_excludes = it->second.as_boolean();
    }
    if (auto it = tbl.find("namespace"); it != tbl.end()) {
        if (!it->second.is_boolean()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidSettings,
                                    "`namespace` must be a boolean");
        }
        settings.namespace_pkg = it->second.as_boolean();
    }
    if (auto it = tbl.find("built-data"); it != tbl.end()) {
        if (!it->second.is_string()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidSettings,
                                    "`built-data` must be a string");
        }
        settings.built_data = it->second.as_string();
    }
    if (auto it = tbl.find("source-distribution-include"); it != tbl.end()) {
        settings.sdist_include = parse_globs(it->second, "source-distribution-include");
    }
    if (auto it = tbl.find("source-distribution-exclude"); it != tbl.end()) {
        settings.sdist_exclude = parse_globs(it->second, "source-distribution-exclude");
    }
    if (auto it = tbl.find("data"); it != tbl.end()) {
        if (!it->second.is_table()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidSettings,
                                    "`data` must be a table");
        }
        for (const auto& [key, val] : it->second.as_table()) {
            auto scheme = parse_data_scheme(key);
            if (!scheme) {
                throw BuildBackendError(BuildBackendError::Kind::InvalidSettings,
                                        "Unknown data scheme `" + key +
                                        "` (expected purelib, platlib, headers, scripts, or data)");
            }
            if (!val.is_string()) {
                throw BuildBackendError(BuildBackendError::Kind::InvalidSettings,
                                        "`data." + key + "` must be a string path");
            }
            settings.data_dirs[*scheme] = val.as_string();
        }
    }
}

} // namespace

std::string_view data_scheme_name(DataScheme scheme) {
    switch (scheme) {
        case DataScheme::Purelib: return "purelib";
        case DataScheme::Platlib: return "platlib";
        case DataScheme::Headers: return "headers";
        case DataScheme::Scripts: return "scripts";
        case DataScheme::Data:    return "data";
    }
    return "data";
}

std::optional<DataScheme> parse_data_scheme(std::string_view name) {
    if (name == "purelib") return DataScheme::Purelib;
    if (name == "platlib") return DataScheme::Platlib;
    if (name == "headers") return DataScheme::Headers;
    if (name == "scripts") return DataScheme::Scripts;
    if (name == "data") return DataScheme::Data;
    return std::nullopt;
}

const std::vector<std::string>& default_exclude_patterns() {
    static const std::vector<std::string> patterns = {
        ".DS_Store",
        ".git",
        ".gitignore",
        ".gitattributes",
        ".hg",
        ".hgignore",
        ".svn",
        ".svnignore",
        ".bzr",
        ".bzrignore",
        "__pycache__",
        "*.pyc",
        "*.pyo",
        ".pytest_cache",
        ".mypy_cache",
        ".ruff_cache",
        ".pytype",
        ".tox",
        ".nox",
        ".venv",
        "venv",
        ".env",
        ".eggs",
        "*.egg-info",
        "*.egg",
        "build",
        "dist",
        ".coverage",
        ".coverage.*",
        "htmlcov",
        ".idea",
        ".vscode",
        "*.swp",
        "*.swo",
        "*~",
        ".ipynb_checkpoints",
        ".hypothesis",
    };
    return patterns;
}

BuildBackendSettings BuildBackendSettings::from_pyproject_toml(std::string_view content) {
    ::toml::value root;
    try {
        root = ::toml::parse_str(std::string(content));
    } catch (const std::exception& e) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidPyprojectToml,
                                std::string("Failed to parse `pyproject.toml`: ") + e.what());
    }

    BuildBackendSettings settings;
    if (!root.is_table()) {
        return settings;
    }

    auto tool_it = root.as_table().find("tool");
    if (tool_it == root.as_table().end() || !tool_it->second.is_table()) {
        return settings;
    }
    const auto& tool_tbl = tool_it->second.as_table();

    // Сначала читаем [tool.uv.build-backend], затем [tool.yv.build-backend] поверх него
    if (auto uv_it = tool_tbl.find("uv"); uv_it != tool_tbl.end() && uv_it->second.is_table()) {
        const auto& uv_tbl = uv_it->second.as_table();
        if (auto bb_it = uv_tbl.find("build-backend"); bb_it != uv_tbl.end() && bb_it->second.is_table()) {
            apply_backend_table(bb_it->second.as_table(), settings);
        }
    }
    if (auto yv_it = tool_tbl.find("yv"); yv_it != tool_tbl.end() && yv_it->second.is_table()) {
        const auto& yv_tbl = yv_it->second.as_table();
        if (auto bb_it = yv_tbl.find("build-backend"); bb_it != yv_tbl.end() && bb_it->second.is_table()) {
            apply_backend_table(bb_it->second.as_table(), settings);
        }
    }
    return settings;
}

BuildBackendSettings BuildBackendSettings::from_source_tree(const std::filesystem::path& source_tree) {
    auto pyproject = source_tree / "pyproject.toml";
    std::ifstream ifs(pyproject, std::ios::binary);
    if (!ifs) {
        throw BuildBackendError(BuildBackendError::Kind::MissingFile,
                                "Failed to read `" + pyproject.string() + "`");
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return from_pyproject_toml(oss.str());
}

std::filesystem::path BuildBackendSettings::resolve_module_root(
    const std::filesystem::path& source_tree) const {
    if (module_root.has_value() && !module_root->empty()) {
        return source_tree / *module_root;
    }
    std::error_code ec;
    auto src_dir = source_tree / "src";
    if (std::filesystem::is_directory(src_dir, ec) && !ec) {
        return src_dir;
    }
    return source_tree;
}

bool BuildBackendSettings::is_default_excluded(const std::filesystem::path& relative_path,
                                               bool /*is_dir*/) const {
    if (!default_excludes) {
        return false;
    }
    auto generic = relative_path.generic_string();
    if (generic.empty()) {
        return false;
    }
    static const auto dir_filter =
        yv::globfilter::GlobDirFilter::from_patterns(default_exclude_patterns(),
                                                     yv::globfilter::PortableGlobParser::Uv);
    // Проверяем каждый сегмент пути (например, `sub/__pycache__/foo.pyc` -> `__pycache__` и `foo.pyc`)
    std::size_t start = 0;
    while (start <= generic.size()) {
        std::size_t slash = generic.find('/', start);
        std::string_view seg = (slash == std::string::npos)
            ? std::string_view(generic).substr(start)
            : std::string_view(generic).substr(start, slash - start);
        if (!seg.empty()) {
            const std::string seg_with_slash = std::string(seg) + "/";
            if (dir_filter.match_file(seg) || dir_filter.match_file(std::string_view(seg_with_slash))) {
                return true;
            }
            // Специальная проверка каталогов вроде `.git` или `.venv`
            if (seg == "__pycache__" || seg == ".git" || seg == ".hg" || seg == ".svn" ||
                seg == ".venv" || seg == "venv" || seg == ".tox" || seg == ".nox" ||
                seg == ".pytest_cache" || seg == ".mypy_cache" || seg == ".ruff_cache" ||
                seg == ".eggs" || seg == "dist" || seg == "build") {
                return true;
            }
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return false;
}

bool BuildBackendSettings::should_include_in_wheel(const std::filesystem::path& relative_path,
                                                   bool is_dir) const {
    auto generic = relative_path.generic_string();
    auto fname = relative_path.filename().generic_string();
    auto matches_glob = [&](const yv::globfilter::PortableGlob& g) {
        if (g.is_match(std::string_view(generic)) || (is_dir && g.can_match_descendant(generic))) {
            return true;
        }
        // Паттерны без `/` (например `*.txt`) матчатся по имени файла на любой глубине (как в uv-build-backend)
        if (g.pattern().find('/') == std::string::npos && !fname.empty()) {
            return g.is_match(std::string_view(fname));
        }
        return false;
    };
    if (is_default_excluded(relative_path, is_dir)) {
        return false;
    }
    for (const auto& g : wheel_exclude) {
        if (matches_glob(g)) {
            return false;
        }
    }
    for (const auto& g : source_exclude) {
        if (matches_glob(g)) {
            return false;
        }
    }
    if (!source_include.empty()) {
        for (const auto& g : source_include) {
            if (matches_glob(g)) {
                return true;
            }
        }
        return false;
    }
    return true;
}

bool BuildBackendSettings::should_include_in_sdist(const std::filesystem::path& relative_path,
                                                   bool is_dir) const {
    auto generic = relative_path.generic_string();
    auto fname = relative_path.filename().generic_string();
    auto matches_glob = [&](const yv::globfilter::PortableGlob& g) {
        if (g.is_match(std::string_view(generic)) || (is_dir && g.can_match_descendant(generic))) {
            return true;
        }
        if (g.pattern().find('/') == std::string::npos && !fname.empty()) {
            return g.is_match(std::string_view(fname));
        }
        return false;
    };
    if (is_default_excluded(relative_path, is_dir)) {
        return false;
    }
    for (const auto& g : sdist_exclude) {
        if (matches_glob(g)) {
            return false;
        }
    }
    for (const auto& g : source_exclude) {
        if (matches_glob(g)) {
            return false;
        }
    }
    if (!source_include.empty()) {
        for (const auto& g : source_include) {
            if (matches_glob(g)) {
                return true;
            }
        }
    }
    if (!sdist_include.empty()) {
        for (const auto& g : sdist_include) {
            if (matches_glob(g)) {
                return true;
            }
        }
        return false;
    }
    return true;
}

} // namespace yv::build_backend
