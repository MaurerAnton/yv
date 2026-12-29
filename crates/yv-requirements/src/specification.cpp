// Реализация объединения источников требований Requirements::from_sources
// (порт uv-requirements/src/specification.rs, extras.rs, script.rs, source_tree.rs).

#include "yv/requirements.hpp"

#include <toml.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>

namespace yv::requirements {

namespace {

// Извлечь массив строк из TOML-узла.
std::vector<std::string> toml_string_array(const toml::value& v) {
    std::vector<std::string> out;
    if (v.is_array()) {
        for (const auto& item : v.as_array()) {
            if (item.is_string()) {
                out.push_back(item.as_string());
            }
        }
    }
    return out;
}

// Загрузить зависимости из pyproject.toml с учётом ExtrasSpecification и DependencyGroups.
void load_pyproject_requirements(const std::filesystem::path& pyproject_path,
                                 const RequirementsOptions& options,
                                 const std::filesystem::path& working_dir,
                                 Requirements& result,
                                 std::vector<requirements_txt::RequirementEntry>& all_entries) {
    std::ifstream in(pyproject_path);
    if (!in.is_open()) {
        return;
    }
    std::string content((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    toml::value root;
    try {
        root = toml::parse_str(content);
    } catch (const std::exception&) {
        return;
    }

    auto base_dir = pyproject_path.has_parent_path() ? pyproject_path.parent_path() : working_dir;
    std::string project_name;
    std::vector<std::pair<std::string, std::string>> raw_deps;

    // 1. [project] name, dependencies, optional-dependencies
    if (root.is_table() && root.as_table().contains("project") &&
        root.as_table().at("project").is_table()) {
        const auto& project_tbl = root.as_table().at("project").as_table();
        if (project_tbl.contains("name") && project_tbl.at("name").is_string()) {
            project_name = project_tbl.at("name").as_string();
            result.project_mut() = yv::PackageName::parse(project_name);
        }
        if (project_tbl.contains("dependencies") && project_tbl.at("dependencies").is_array()) {
            for (const auto& dep : toml_string_array(project_tbl.at("dependencies"))) {
                raw_deps.emplace_back(dep, "prod");
            }
        }
        if (project_tbl.contains("optional-dependencies") &&
            project_tbl.at("optional-dependencies").is_table()) {
            const auto& opt_tbl = project_tbl.at("optional-dependencies").as_table();
            for (const auto& [extra_name_raw, arr_val] : opt_tbl) {
                auto extra_name = yv::PackageName::normalize(extra_name_raw);
                // Применяем фильтр ExtrasSpecification.
                if (options.extras.is_empty()) {
                    continue;
                }
                yv::ExtraName en(extra_name);
                if (!options.extras.contains(en) && !options.extras.history().all_extras) {
                    continue;
                }
                if (options.extras.include().kind == configuration::IncludeExtras::Kind::Some) {
                    bool found = false;
                    for (const auto& e : options.extras.include().extras) {
                        if (e.as_str() == extra_name) {
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        continue;
                    }
                }
                for (const auto& dep : toml_string_array(arr_val)) {
                    raw_deps.emplace_back(dep, "extra:" + extra_name);
                }
            }
        }
    }

    // 2. [dependency-groups] (PEP 735)
    if (root.is_table() && root.as_table().contains("dependency-groups")) {
        const auto& groups_val = root.as_table().at("dependency-groups");
        if (groups_val.is_table()) {
            const auto& grp_tbl = groups_val.as_table();
            bool no_groups_requested =
                options.groups.explicit_names().empty() &&
                !options.groups.history().all_groups;
            if (!no_groups_requested) {
                for (const auto& [grp_name_raw, arr_val] : grp_tbl) {
                    auto grp_name = yv::PackageName::normalize(grp_name_raw);
                    if (!options.groups.contains(yv::GroupName(grp_name)) &&
                        !options.groups.history().all_groups) {
                        continue;
                    }
                    if (arr_val.is_array()) {
                        for (const auto& item : arr_val.as_array()) {
                            if (item.is_string()) {
                                raw_deps.emplace_back(item.as_string(), "group:" + grp_name);
                            } else if (item.is_table() &&
                                       item.as_table().contains("include-group") &&
                                       item.as_table().at("include-group").is_string()) {
                                auto inc = item.as_table().at("include-group").as_string();
                                if (grp_tbl.contains(inc) && grp_tbl.at(inc).is_array()) {
                                    for (const auto& sub : toml_string_array(grp_tbl.at(inc))) {
                                        raw_deps.emplace_back(sub, "group:" + grp_name);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    for (const auto& [dep_str, group_tag] : raw_deps) {
        try {
            auto req = requirements_txt::RequirementsTxtRequirement::parse(dep_str, base_dir, false);
            requirements_txt::RequirementEntry entry;
            entry.requirement = std::move(req);
            entry.origin = requirements_txt::RequirementOrigin{pyproject_path, 0, 1};
            all_entries.push_back(entry);
        } catch (const std::exception&) {
            (void)group_tag;
        }
    }
}

// Загрузить требования из файла requirements.txt.
void load_requirements_txt(const std::filesystem::path& path,
                           const std::filesystem::path& working_dir,
                           Requirements& result,
                           std::vector<requirements_txt::RequirementEntry>& all_entries) {
    auto parsed = requirements_txt::RequirementsTxt::parse(path, working_dir);
    if (!parsed.pip_options().index_url.has_value() &&
        parsed.pip_options().extra_index_urls.empty() &&
        parsed.pip_options().find_links.empty() &&
        !parsed.pip_options().no_index && !parsed.pip_options().require_hashes &&
        parsed.pip_options().trusted_hosts.empty() &&
        !parsed.pip_options().pre && !parsed.pip_options().no_deps) {
        // Пустые опции
    } else {
        result.pip_options_mut().merge_from(parsed.pip_options());
    }

    for (const auto& entry : parsed.requirements()) {
        all_entries.push_back(entry);
    }
    for (const auto& entry : parsed.editables()) {
        all_entries.push_back(entry);
    }
    for (const auto& entry : parsed.constraints()) {
        all_entries.push_back(entry);
        result.constraints_mut().push_back(entry.to_dist_requirement());
    }
}

// Загрузить требования из PEP 723 скрипта или метаданных.
void load_pep723(yv::scripts::Pep723Metadata metadata,
                 const std::filesystem::path& script_path,
                 const std::filesystem::path& working_dir,
                 Requirements& result,
                 std::vector<requirements_txt::RequirementEntry>& all_entries) {
    auto base_dir = script_path.has_parent_path() ? script_path.parent_path() : working_dir;
    for (const auto& dep_str : metadata.dependencies) {
        try {
            auto req = requirements_txt::RequirementsTxtRequirement::parse(dep_str, base_dir, false);
            requirements_txt::RequirementEntry entry;
            entry.requirement = std::move(req);
            if (!script_path.empty()) {
                entry.origin = requirements_txt::RequirementOrigin{script_path, 0, 1};
            }
            all_entries.push_back(entry);
        } catch (const std::exception&) {
            // Игнорируем невалидные строки PEP 723 зависимостей при сборке спецификации
        }
    }

    // Извлечь [tool.uv] constraint-dependencies и override-dependencies, если присутствуют.
    if (!metadata.raw.empty()) {
        toml::value root;
        try {
            root = toml::parse_str(metadata.raw);
            if (root.is_table()) {
                auto tool_it = root.as_table().find("tool");
                if (tool_it != root.as_table().end() && tool_it->second.is_table()) {
                    auto uv_it = tool_it->second.as_table().find("uv");
                    if (uv_it != tool_it->second.as_table().end() && uv_it->second.is_table()) {
                        const auto& uv_tbl = uv_it->second.as_table();
                        if (auto c_it = uv_tbl.find("constraint-dependencies");
                            c_it != uv_tbl.end()) {
                            for (const auto& c_str : toml_string_array(c_it->second)) {
                                try {
                                    auto req = requirements_txt::RequirementsTxtRequirement::parse(
                                        c_str, base_dir, false);
                                    requirements_txt::RequirementEntry ce;
                                    ce.requirement = std::move(req);
                                    if (!script_path.empty()) {
                                        ce.origin = requirements_txt::RequirementOrigin{
                                            script_path, 0, 1};
                                    }
                                    all_entries.push_back(ce);
                                    result.constraints_mut().push_back(ce.to_dist_requirement());
                                } catch (const std::exception&) {
                                }
                            }
                        }
                        if (auto o_it = uv_tbl.find("override-dependencies");
                            o_it != uv_tbl.end()) {
                            for (const auto& o_str : toml_string_array(o_it->second)) {
                                try {
                                    auto req = requirements_txt::RequirementsTxtRequirement::parse(
                                        o_str, base_dir, false);
                                    requirements_txt::RequirementEntry oe;
                                    oe.requirement = std::move(req);
                                    if (!script_path.empty()) {
                                        oe.origin = requirements_txt::RequirementOrigin{
                                            script_path, 0, 1};
                                    }
                                    all_entries.push_back(oe);
                                    result.overrides_mut().push_back(oe.to_dist_requirement());
                                } catch (const std::exception&) {
                                }
                            }
                        }
                    }
                }
            }
        } catch (const std::exception&) {
        }
    }
}

} // namespace

// ============================================================
// Requirements::from_sources
// ============================================================

Requirements Requirements::from_sources(const std::vector<RequirementsSource>& sources,
                                        const RequirementsOptions& options) {
    Requirements result;
    result.pip_options_ = options.pip_options;
    std::vector<requirements_txt::RequirementEntry> all_entries;

    // Предварительно копируем явные constraints и overrides из опций.
    for (const auto& c : options.constraints.requirements()) {
        result.constraints_.push_back(yv::dist::Requirement(c));
    }
    for (const auto& o : options.overrides.global_requirements()) {
        result.overrides_.push_back(yv::dist::Requirement(o));
    }

    for (const auto& src : sources) {
        switch (src.kind()) {
        case RequirementsSource::Kind::Package: {
            if (src.requirement().has_value()) {
                requirements_txt::RequirementEntry entry;
                entry.requirement = *src.requirement();
                all_entries.push_back(entry);
            }
            break;
        }
        case RequirementsSource::Kind::Editable: {
            if (src.requirement().has_value()) {
                requirements_txt::RequirementEntry entry;
                entry.requirement = *src.requirement();
                entry.editable = true;
                all_entries.push_back(entry);
            }
            break;
        }
        case RequirementsSource::Kind::EditablePath: {
            std::filesystem::path p = src.path();
            std::string url_str = p.string();
            try {
                auto req = requirements_txt::RequirementsTxtRequirement::parse(
                    url_str, p.has_parent_path() ? p.parent_path() : std::filesystem::path{}, true);
                requirements_txt::RequirementEntry entry;
                entry.requirement = std::move(req);
                entry.editable = true;
                all_entries.push_back(entry);
            } catch (const std::exception&) {
            }
            break;
        }
        case RequirementsSource::Kind::RequirementsTxt:
        case RequirementsSource::Kind::Extensionless: {
            auto base_dir = src.path().has_parent_path() ? src.path().parent_path()
                                                         : std::filesystem::path{};
            load_requirements_txt(src.path(), base_dir, result, all_entries);
            break;
        }
        case RequirementsSource::Kind::Pyproject: {
            auto base_dir = src.path().has_parent_path() ? src.path().parent_path()
                                                         : std::filesystem::path{};
            load_pyproject_requirements(src.path(), options, base_dir, result, all_entries);
            // Попытка загрузить workspace-конфигурацию, если она есть.
            if (auto ws = yv::workspace::Workspace::load(base_dir)) {
                result.workspace_ = std::move(*ws);
            }
            break;
        }
        case RequirementsSource::Kind::SetupPy:
        case RequirementsSource::Kind::SetupCfg:
        case RequirementsSource::Kind::SetupPyAndCfg: {
            // Для setup.py/setup.cfg ищем соседний pyproject.toml, если присутствует.
            auto dir = src.path().parent_path();
            auto pyproject = dir / "pyproject.toml";
            if (std::filesystem::exists(pyproject)) {
                load_pyproject_requirements(pyproject, options, dir, result, all_entries);
            }
            break;
        }
        case RequirementsSource::Kind::Pep723Script:
        case RequirementsSource::Kind::Pep723Metadata: {
            yv::scripts::Pep723Metadata meta;
            std::filesystem::path script_path;
            if (src.kind() == RequirementsSource::Kind::Pep723Metadata &&
                src.pep723_metadata().has_value()) {
                meta = *src.pep723_metadata();
            } else {
                script_path = src.path();
                auto parsed = yv::scripts::Pep723Script::from_path(script_path);
                if (parsed.ok() && parsed.value().has_value()) {
                    meta = parsed.value()->metadata;
                }
            }
            auto base_dir = script_path.has_parent_path() ? script_path.parent_path()
                                                          : std::filesystem::path{};
            load_pep723(std::move(meta), script_path, base_dir, result, all_entries);
            break;
        }
        case RequirementsSource::Kind::Group: {
            // Группа из pyproject.toml: принудительно включаем указанную группу.
            auto pyproject = src.path();
            // Если передан путь к директории, добавим pyproject.toml.
            if (std::filesystem::is_directory(pyproject)) {
                pyproject = pyproject / "pyproject.toml";
            }
            RequirementsOptions grp_opts = options;
            grp_opts.groups = configuration::DependencyGroups::from_group(
                yv::GroupName(yv::PackageName::normalize(src.group_name())));
            auto base_dir = pyproject.has_parent_path() ? pyproject.parent_path()
                                                        : std::filesystem::path{};
            load_pyproject_requirements(pyproject, grp_opts, base_dir, result, all_entries);
            break;
        }
        case RequirementsSource::Kind::Stdin: {
            std::ostringstream ss;
            ss << std::cin.rdbuf();
            auto parsed = requirements_txt::RequirementsTxt::parse_str(ss.str(), {});
            result.pip_options_mut().merge_from(parsed.pip_options());
            for (const auto& e : parsed.requirements()) {
                all_entries.push_back(e);
            }
            for (const auto& e : parsed.editables()) {
                all_entries.push_back(e);
            }
            for (const auto& e : parsed.constraints()) {
                all_entries.push_back(e);
                result.constraints_.push_back(e.to_dist_requirement());
            }
            break;
        }
        }
    }

    // Фильтрация через Excludes и NoSources, затем преобразование в yv::dist::Requirement.
    for (const auto& entry : all_entries) {
        auto dist_req = entry.to_dist_requirement();
        const auto& pkg_name = dist_req.requirement.name;

        // Применяем Excludes для зависимостей верхнего уровня.
        if (!pkg_name.empty()) {
            yv::PackageName pn(pkg_name);
            if (options.excludes.contains(pn)) {
                continue;
            }
            // Применяем NoSources: сбрасываем локальный/прямой источник на реестр.
            if (options.no_sources.all_disabled() || options.no_sources.for_package(pn)) {
                if (dist_req.source.is_registry()) {
                    // уже реестр
                } else if (!entry.requirement.direct_url().has_value() || !entry.editable) {
                    dist_req.source = yv::dist::RequirementSource::registry();
                }
            }
        }

        result.requirements_.push_back(std::move(dist_req));
    }
    result.entries_ = std::move(all_entries);

    // Применяем constraints к списку требований (сохраняя исходный список в constraints_).
    if (!result.constraints_.empty() && !result.requirements_.empty()) {
        std::vector<yv::Requirement> plain_reqs;
        plain_reqs.reserve(result.requirements_.size());
        for (const auto& r : result.requirements_) {
            plain_reqs.push_back(r.requirement);
        }
        auto constrained = options.constraints.apply(plain_reqs);
        if (constrained.size() == result.requirements_.size()) {
            for (std::size_t i = 0; i < constrained.size(); ++i) {
                result.requirements_[i].requirement = std::move(constrained[i]);
            }
        }
    }

    return result;
}

} // namespace yv::requirements
