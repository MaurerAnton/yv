// yv-workspace: реализация плоских групп зависимостей PEP 735 с раскрытием
// `{include-group = "..."}`, проверкой циклов и ограничением глубины рекурсии.
#include "yv/workspace/dependency_groups.hpp"

#include <algorithm>
#include <sstream>

namespace yv::workspace {

namespace {

// Нормализованное имя встроенной группы `dev` (PEP 735 / tool.uv.dev-dependencies).
constexpr std::string_view DEV_GROUP_NAME = "dev";

// Внутренняя ошибка развёртывания группы (без префикса проекта/пути).
struct InnerGroupError {
    DependencyGroupError::Kind kind{DependencyGroupError::Kind::GroupParseError};
    std::string message;
    std::string group;
    std::string parent_group;
    std::string cycle_repr;
    std::string specifier_repr;
};

// Найти цикл в стеке предков: от первого вхождения `name` до конца.
std::vector<GroupName> find_cycle(const std::vector<GroupName>& parents,
                                  const GroupName& name) {
    std::vector<GroupName> cycle;
    auto it = std::find(parents.begin(), parents.end(), name);
    if (it != parents.end()) {
        cycle.assign(it, parents.end());
    }
    return cycle;
}

// Рекурсивно развернуть одну группу с учётом стека предков.
void resolve_group(std::map<GroupName, FlatDependencyGroup>& resolved,
                   const std::map<GroupName, std::vector<yv::pypi::DependencyGroupSpecifier>>& groups,
                   const std::map<GroupName, std::string>& settings,
                   const GroupName& name,
                   std::vector<GroupName>& parents) {
    // Если группа уже развёрнута — копируем результат в текущий стек.
    if (auto it = resolved.find(name); it != resolved.end()) {
        return;
    }

    // Проверяем, что группа определена в [dependency-groups].
    auto grp_it = groups.find(name);
    if (grp_it == groups.end()) {
        InnerGroupError err;
        err.kind = DependencyGroupError::Kind::GroupNotFound;
        err.group = name.as_str();
        err.parent_group = parents.empty() ? std::string{} : parents.back().as_str();
        err.message = "Failed to find group `" + name.as_str() + "` included by `" +
                      err.parent_group + "`";
        throw err;
    }

    // Проверяем цикл: PEP 735 запрещает самовключение и циклические ссылки.
    if (std::find(parents.begin(), parents.end(), name) != parents.end()) {
        auto cycle = find_cycle(parents, name);
        cycle.push_back(name);
        InnerGroupError err;
        err.kind = DependencyGroupError::Kind::DependencyGroupCycle;
        err.group = name.as_str();
        err.cycle_repr = format_dependency_group_cycle(cycle);
        err.message = "Detected a cycle in `dependency-groups`: " + err.cycle_repr;
        throw err;
    }

    // Ограничиваем глубину рекурсии.
    if (parents.size() >= MAX_GROUP_INCLUDE_DEPTH) {
        InnerGroupError err;
        err.kind = DependencyGroupError::Kind::GroupIncludeDepthExceeded;
        err.group = name.as_str();
        err.message = "Exceeded the maximum recursion depth of " +
                      std::to_string(MAX_GROUP_INCLUDE_DEPTH) +
                      " while including group `" + name.as_str() + "`";
        throw err;
    }

    parents.push_back(name);

    FlatDependencyGroup flat;
    // Если для группы задан `requires-python` в `[tool.uv.dependency-groups]`.
    if (auto sit = settings.find(name); sit != settings.end() && !sit->second.empty()) {
        flat.requires_python = VersionSpecifiers::parse(sit->second);
    }

    for (const auto& spec : grp_it->second) {
        if (spec.kind == yv::pypi::DependencyGroupSpecifier::Kind::Requirement) {
            try {
                auto req = Requirement::parse(spec.requirement_str);
                flat.requirements.push_back(std::move(req));
            } catch (const Pep508Error& e) {
                InnerGroupError err;
                err.kind = DependencyGroupError::Kind::GroupParseError;
                err.group = name.as_str();
                err.specifier_repr = spec.requirement_str;
                err.message = "Failed to parse entry in group `" + name.as_str() +
                              "`: `" + spec.requirement_str + "`";
                throw err;
            } catch (const std::exception& e) {
                InnerGroupError err;
                err.kind = DependencyGroupError::Kind::GroupParseError;
                err.group = name.as_str();
                err.specifier_repr = spec.requirement_str;
                err.message = "Failed to parse entry in group `" + name.as_str() +
                              "`: `" + spec.requirement_str + "` (" + e.what() + ")";
                throw err;
            }
        } else {
            // Транзитивное включение другой группы.
            GroupName included = GroupName::parse(spec.include_group);
            resolve_group(resolved, groups, settings, included, parents);
            if (auto inc_it = resolved.find(included); inc_it != resolved.end()) {
                flat.requirements.insert(flat.requirements.end(),
                                         inc_it->second.requirements.begin(),
                                         inc_it->second.requirements.end());
                if (!flat.requires_python.has_value() && inc_it->second.requires_python.has_value()) {
                    flat.requires_python = inc_it->second.requires_python;
                }
            }
        }
    }

    parents.pop_back();
    resolved.emplace(name, std::move(flat));
}

// Преобразовать внутреннюю ошибку в публичную с подстановкой спецсообщения про `dev`.
DependencyGroupError enrich_with_dev(const InnerGroupError& inner,
                                     const std::string& pkg,
                                     const std::string& path,
                                     bool has_legacy_dev) {
    if (has_legacy_dev && GroupName::is_valid(DEV_GROUP_NAME)) {
        try {
            GroupName dev_grp = GroupName::parse(DEV_GROUP_NAME);
            if (inner.kind == DependencyGroupError::Kind::GroupNotFound &&
                inner.group == dev_grp.as_str()) {
                return DependencyGroupError(
                    DependencyGroupError::Kind::DevGroupInclude,
                    pkg, path,
                    "Group `" + inner.parent_group +
                        "` includes the `dev` group (`include = \"dev\"`), but only "
                        "`tool.uv.dev-dependencies` was found. To reference the `dev` group via "
                        "an `include`, remove the `tool.uv.dev-dependencies` section and add any "
                        "development dependencies to the `dev` entry in the `[dependency-groups]` "
                        "table instead.",
                    inner.group, inner.parent_group);
            }
            if (inner.kind == DependencyGroupError::Kind::SettingsGroupNotFound &&
                inner.group == dev_grp.as_str()) {
                return DependencyGroupError(
                    DependencyGroupError::Kind::SettingsDevGroupInclude,
                    pkg, path,
                    "`[tool.uv.dependency-groups]` specifies the `dev` group, but only "
                    "`tool.uv.dev-dependencies` was found. To reference the `dev` group, remove "
                    "the `tool.uv.dev-dependencies` section and add any development dependencies "
                    "to the `dev` entry in the `[dependency-groups]` table instead.",
                    inner.group);
            }
        } catch (...) {
            // Невозможно при константном валидном имени `dev`.
        }
    }
    return DependencyGroupError(inner.kind, pkg, path, inner.message,
                                inner.group, inner.parent_group,
                                inner.cycle_repr, inner.specifier_repr);
}

} // namespace

std::string format_dependency_group_cycle(const std::vector<GroupName>& cycle) {
    if (cycle.empty()) return {};
    std::ostringstream oss;
    oss << '`' << cycle.front().as_str() << '`';
    for (std::size_t i = 1; i < cycle.size(); ++i) {
        oss << " -> `" << cycle[i].as_str() << '`';
    }
    oss << " -> `" << cycle.front().as_str() << '`';
    return oss.str();
}

FlatDependencyGroups FlatDependencyGroups::from_pyproject_toml(
    const std::string& path,
    const yv::pypi::DependencyGroups& dep_groups,
    const std::optional<PackageName>& package_name,
    const std::optional<std::vector<Requirement>>& legacy_dev_dependencies,
    const std::map<GroupName, std::string>& settings_requires_python) {
    const std::string pkg = package_name ? package_name->as_str() : std::string{};

    // Собираем таблицу групп в map по нормализованному имени.
    std::map<GroupName, std::vector<yv::pypi::DependencyGroupSpecifier>> table;
    for (const auto& [name, specs] : dep_groups.entries) {
        table[name] = specs;
    }

    // Проверяем, что все группы в [tool.uv.dependency-groups] определены в [dependency-groups].
    for (const auto& [gname, _] : settings_requires_python) {
        if (table.find(gname) == table.end()) {
            InnerGroupError inner;
            inner.kind = DependencyGroupError::Kind::SettingsGroupNotFound;
            inner.group = gname.as_str();
            inner.message = "Failed to find group `" + gname.as_str() +
                            "` specified in `[tool.uv.dependency-groups]`";
            throw enrich_with_dev(inner, pkg, path, legacy_dev_dependencies.has_value());
        }
    }

    std::map<GroupName, FlatDependencyGroup> resolved;
    for (const auto& [name, _] : table) {
        std::vector<GroupName> parents;
        try {
            resolve_group(resolved, table, settings_requires_python, name, parents);
        } catch (const InnerGroupError& inner) {
            throw enrich_with_dev(inner, pkg, path, legacy_dev_dependencies.has_value());
        }
    }

    // Добавляем устаревшую группу `dev` из `[tool.uv].dev-dependencies`, если задана.
    // Примечание: другие группы не могут включать её через include-group — это сделано намеренно.
    if (legacy_dev_dependencies.has_value()) {
        GroupName dev_group = GroupName::parse(DEV_GROUP_NAME);
        auto& entry = resolved[dev_group];
        entry.requirements.insert(entry.requirements.end(),
                                  legacy_dev_dependencies->begin(),
                                  legacy_dev_dependencies->end());
    }

    return FlatDependencyGroups(std::move(resolved));
}

const FlatDependencyGroup* FlatDependencyGroups::get(const GroupName& group) const {
    auto it = groups_.find(group);
    return it != groups_.end() ? &it->second : nullptr;
}

bool FlatDependencyGroups::contains(const GroupName& group) const {
    return groups_.find(group) != groups_.end();
}

void FlatDependencyGroups::insert(GroupName name, FlatDependencyGroup group) {
    groups_.insert_or_assign(std::move(name), std::move(group));
}

std::vector<GroupName> FlatDependencyGroups::keys() const {
    std::vector<GroupName> out;
    out.reserve(groups_.size());
    for (const auto& [k, _] : groups_) out.push_back(k);
    return out;
}

} // namespace yv::workspace
