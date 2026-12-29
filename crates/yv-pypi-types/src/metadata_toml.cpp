// Разбор pyproject.toml через toml11 (таблица [project] и [build-system])

#include "yv/pypi_types/metadata.hpp"

#include <toml.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace yv::pypi {

namespace {

std::vector<std::string> read_string_array(const ::toml::value& v, std::string_view field_name) {
    if (!v.is_array()) {
        throw MetadataError(MetadataError::Kind::InvalidPyprojectTomlSchema,
                            "Expected array for `" + std::string(field_name) + "`", std::string(field_name));
    }
    std::vector<std::string> out;
    for (const auto& item : v.as_array()) {
        if (!item.is_string()) {
            throw MetadataError(MetadataError::Kind::InvalidPyprojectTomlSchema,
                                "Expected string element in `" + std::string(field_name) + "`",
                                std::string(field_name));
        }
        out.push_back(item.as_string().str);
    }
    return out;
}

const ::toml::value* find_project_table(const ::toml::value& root) {
    if (!root.is_table()) return nullptr;
    const auto& tbl = root.as_table();
    auto it = tbl.find("project");
    if (it == tbl.end() || !it->second.is_table()) return nullptr;
    return &it->second;
}

} // namespace

ResolutionMetadata ResolutionMetadata::from_pyproject_toml(std::string_view content) {
    ::toml::value root;
    try {
        root = ::toml::parse_str(std::string(content));
    } catch (const std::exception& e) {
        throw MetadataError(MetadataError::Kind::InvalidPyprojectTomlSyntax,
                            std::string("Invalid `pyproject.toml`: ") + e.what());
    }

    const ::toml::value* project = find_project_table(root);
    if (!project) {
        throw MetadataError(MetadataError::Kind::MissingName,
                            "`pyproject.toml` is using the `[project]` table, but the required `project.name` field is not set");
    }
    const auto& tbl = project->as_table();

    ResolutionMetadata res;

    auto name_it = tbl.find("name");
    if (name_it == tbl.end() || !name_it->second.is_string() || name_it->second.as_string().str.empty()) {
        throw MetadataError(MetadataError::Kind::MissingName,
                            "`pyproject.toml` is using the `[project]` table, but the required `project.name` field is not set");
    }
    res.name = PackageName::parse(name_it->second.as_string().str);

    // Проверка на поэзию без project.version (паритет с upstream MetadataError::PoetrySyntax).
    auto ver_it = tbl.find("version");
    if (ver_it != tbl.end() && ver_it->second.is_string()) {
        res.version = Version::parse(ver_it->second.as_string().str);
    } else {
        // Если версия помечена как dynamic в pyproject.toml — оставляем 0.0.0 до загрузки из БД.
        auto dyn_it = tbl.find("dynamic");
        bool version_dynamic = false;
        if (dyn_it != tbl.end() && dyn_it->second.is_array()) {
            for (const auto& d : dyn_it->second.as_array()) {
                if (d.is_string() && d.as_string().str == "version") {
                    version_dynamic = true;
                    break;
                }
            }
        }
        if (!version_dynamic) {
            throw MetadataError(MetadataError::Kind::FieldNotFound,
                                "Metadata field Version not found", "Version");
        }
        res.version = Version::parse("0.0.0");
        res.dynamic = true;
    }

    auto deps_it = tbl.find("dependencies");
    if (deps_it != tbl.end()) {
        auto deps = read_string_array(deps_it->second, "dependencies");
        for (const auto& raw : deps) {
            res.requires_dist.push_back(Requirement::parse(raw));
        }
    }

    auto rp_it = tbl.find("requires-python");
    if (rp_it != tbl.end() && rp_it->second.is_string()) {
        res.requires_python = VersionSpecifiers::parse(rp_it->second.as_string().str);
    }

    // PEP 621 optional-dependencies -> provides-extra.
    auto opt_it = tbl.find("optional-dependencies");
    if (opt_it != tbl.end() && opt_it->second.is_table()) {
        for (const auto& [extra_key, extra_val] : opt_it->second.as_table()) {
            res.provides_extra.push_back(ExtraName::parse(extra_key));
            auto items = read_string_array(extra_val, "optional-dependencies");
            for (const auto& raw : items) {
                res.requires_dist.push_back(Requirement::parse(raw));
            }
        }
        std::sort(res.provides_extra.begin(), res.provides_extra.end());
        res.provides_extra.erase(std::unique(res.provides_extra.begin(), res.provides_extra.end()),
                                 res.provides_extra.end());
    }

    return res;
}

BuildRequires BuildRequires::from_pyproject_toml(std::string_view content,
                                                 const std::optional<PackageName>& package_name) {
    ::toml::value root;
    try {
        root = ::toml::parse_str(std::string(content));
    } catch (const std::exception& e) {
        throw MetadataError(MetadataError::Kind::InvalidPyprojectTomlSyntax,
                            std::string("Invalid `pyproject.toml`: ") + e.what());
    }

    BuildRequires br;
    br.name = package_name;

    if (const ::toml::value* project = find_project_table(root)) {
        const auto& tbl = project->as_table();
        if (auto name_it = tbl.find("name");
            name_it != tbl.end() && name_it->second.is_string() &&
            !name_it->second.as_string().str.empty()) {
            br.name = PackageName::parse(name_it->second.as_string().str);
        }
    }

    if (root.is_table()) {
        const auto& tbl = root.as_table();
        auto bs_it = tbl.find("build-system");
        if (bs_it != tbl.end() && bs_it->second.is_table()) {
            const auto& bs = bs_it->second.as_table();
            auto req_it = bs.find("requires");
            if (req_it != bs.end()) {
                auto reqs = read_string_array(req_it->second, "build-system.requires");
                for (const auto& raw : reqs) {
                    br.requires_dist.push_back(Requirement::parse(raw));
                }
            }
        }
    }
    return br;
}

} // namespace yv::pypi
