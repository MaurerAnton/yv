// Реализация Manifest: применение overrides, поиск constraints и overrides по имени пакета

#include "yv/resolver_types/manifest.hpp"

namespace yv::resolver {

std::vector<yv::dist::Requirement> Manifest::apply_overrides(
    const std::vector<yv::dist::Requirement>& reqs) const {
    if (overrides.empty()) {
        return reqs;
    }

    std::vector<yv::dist::Requirement> result;
    result.reserve(reqs.size());
    for (const auto& req : reqs) {
        yv::PackageName pkg_name(req.name());
        if (is_excluded(pkg_name)) {
            continue;
        }
        auto ov = find_override(pkg_name);
        if (ov.has_value()) {
            result.push_back(*ov);
        } else {
            result.push_back(req);
        }
    }
    return result;
}

std::optional<yv::dist::Requirement> Manifest::find_constraint(
    const yv::PackageName& name) const {
    for (const auto& c : constraints) {
        if (yv::PackageName(c.name()) == name) {
            return c;
        }
    }
    return std::nullopt;
}

std::optional<yv::dist::Requirement> Manifest::find_override(
    const yv::PackageName& name) const {
    for (const auto& o : overrides) {
        if (yv::PackageName(o.name()) == name) {
            return o;
        }
    }
    return std::nullopt;
}

} // namespace yv::resolver
