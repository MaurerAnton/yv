#include "yv/configuration/groups_extras.hpp"

#include <algorithm>

namespace yv::configuration {

// ============================================================
// DependencyGroups
// ============================================================

bool IncludeGroups::contains(const yv::GroupName& group) const noexcept {
    if (kind == Kind::All) return true;
    return std::find(groups.begin(), groups.end(), group) != groups.end();
}

DependencyGroups DependencyGroups::from_history(DependencyGroupsHistory history) {
    auto final_history = history;
    auto group = history.group;
    auto only_group = history.only_group;
    auto no_group = history.no_group;

    if (history.dev_mode.has_value()) {
        switch (*history.dev_mode) {
            case DevMode::Include: group.push_back(yv::DEV_DEPENDENCIES); break;
            case DevMode::Only:    only_group.push_back(yv::DEV_DEPENDENCIES); break;
            case DevMode::Exclude: no_group.push_back(yv::DEV_DEPENDENCIES); break;
        }
    }

    const bool only_groups = !only_group.empty();
    const bool default_groups = !history.no_default_groups && !only_groups;

    IncludeGroups include;
    if (history.all_groups) {
        include = IncludeGroups::all();
    } else {
        group.insert(group.end(), only_group.begin(), only_group.end());
        if (default_groups) {
            if (history.defaults.is_all()) {
                include = IncludeGroups::all();
            } else {
                group.insert(group.end(),
                             history.defaults.groups().begin(),
                             history.defaults.groups().end());
                include = IncludeGroups::some(std::move(group));
            }
        } else {
            include = IncludeGroups::some(std::move(group));
        }
    }

    DependencyGroups out;
    out.include_ = std::move(include);
    out.exclude_ = std::move(no_group);
    out.only_groups_ = only_groups;
    out.history_ = std::move(final_history);
    return out;
}

DependencyGroups DependencyGroups::from_args(std::optional<DevMode> dev_mode,
                                             std::vector<yv::GroupName> group,
                                             std::vector<yv::GroupName> no_group,
                                             bool no_default_groups,
                                             std::vector<yv::GroupName> only_group,
                                             bool all_groups) {
    DependencyGroupsHistory h;
    h.dev_mode = dev_mode;
    h.group = std::move(group);
    h.no_group = std::move(no_group);
    h.no_default_groups = no_default_groups;
    h.only_group = std::move(only_group);
    h.all_groups = all_groups;
    h.defaults = yv::DefaultGroups::list({});
    return from_history(std::move(h));
}

DependencyGroups DependencyGroups::from_dev_mode(DevMode dev_mode) {
    DependencyGroupsHistory h;
    h.dev_mode = dev_mode;
    return from_history(std::move(h));
}

DependencyGroups DependencyGroups::from_group(yv::GroupName group) {
    DependencyGroupsHistory h;
    h.group.push_back(std::move(group));
    return from_history(std::move(h));
}

DependencyGroups DependencyGroups::from_all_groups() {
    DependencyGroupsHistory h;
    h.all_groups = true;
    return from_history(std::move(h));
}

DependencyGroups DependencyGroups::with_defaults(const yv::DefaultGroups& defaults) const {
    auto h = history_;
    h.defaults = defaults;
    return from_history(std::move(h));
}

bool DependencyGroups::contains(const yv::GroupName& group) const noexcept {
    if (std::find(exclude_.begin(), exclude_.end(), group) != exclude_.end()) return false;
    return include_.contains(group);
}

bool DependencyGroups::contains_because_default(const yv::GroupName& group) const noexcept {
    if (history_.all_groups || !history_.only_group.empty()) return false;
    if (history_.no_default_groups) return false;
    if (history_.dev_mode == DevMode::Only || history_.dev_mode == DevMode::Exclude) return false;
    if (!history_.defaults.is_list()) return true;
    return std::find(history_.defaults.groups().begin(),
                     history_.defaults.groups().end(),
                     group) != history_.defaults.groups().end();
}

std::vector<yv::GroupName> DependencyGroups::group_names(
    const std::vector<yv::GroupName>& all_names) const {
    std::vector<yv::GroupName> out;
    for (const auto& name : all_names) {
        if (contains(name)) out.push_back(name);
    }
    return out;
}

std::vector<yv::GroupName> DependencyGroups::explicit_names() const {
    std::vector<yv::GroupName> out;
    out.insert(out.end(), history_.group.begin(), history_.group.end());
    out.insert(out.end(), history_.no_group.begin(), history_.no_group.end());
    out.insert(out.end(), history_.only_group.begin(), history_.only_group.end());
    if (history_.dev_mode == DevMode::Include) out.push_back(yv::DEV_DEPENDENCIES);
    return out;
}

std::vector<std::string> DependencyGroupsHistory::as_flags_pretty() const {
    std::vector<std::string> flags;
    if (dev_mode.has_value()) flags.emplace_back(dev_mode_as_flag(*dev_mode));
    if (!group.empty()) flags.emplace_back("--group");
    if (!no_group.empty()) flags.emplace_back("--no-group");
    if (!only_group.empty()) flags.emplace_back("--only-group");
    if (all_groups) flags.emplace_back("--all-groups");
    if (no_default_groups) flags.emplace_back("--no-default-groups");
    return flags;
}

} // namespace yv::configuration
