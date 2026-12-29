// Запросы к Lock: проверка satisfies(), извлечение preferences(), LockPin и вспомогательные функции.

#include "yv/lock/operations.hpp"

#include <algorithm>
#include <sstream>

namespace yv::lock {

namespace {

std::string norm_name(std::string_view n) {
    return yv::PackageName(std::string(n)).as_str();
}

} // namespace

// ============================================================================
// Lock: проверка актуальности satisfies()
// ============================================================================

bool Lock::satisfies(const std::vector<RootRequirement>& root_packages,
                     const std::optional<std::string>& requires_python_val,
                     const std::vector<std::string>& requirements) const {
    if (version != LOCK_VERSION) return false;

    if (requires_python_val.has_value() &&
        (!requires_python.has_value() || *requires_python != *requires_python_val)) {
        return false;
    }

    if (requirements.size() != manifest.requirements.size()) return false;
    {
        std::vector<std::string> a = requirements;
        std::vector<std::string> b = manifest.requirements;
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());
        if (a != b) return false;
    }

    if (root_packages.size() != manifest.members.size()) return false;
    {
        std::vector<std::string> expected_members;
        expected_members.reserve(root_packages.size());
        for (const auto& rp : root_packages) expected_members.push_back(norm_name(rp.name));
        std::vector<std::string> actual_members;
        actual_members.reserve(manifest.members.size());
        for (const auto& m : manifest.members) actual_members.push_back(norm_name(m));
        std::sort(expected_members.begin(), expected_members.end());
        std::sort(actual_members.begin(), actual_members.end());
        if (expected_members != actual_members) return false;
    }

    auto normalize_set = [](std::vector<std::string> items) {
        for (auto& s : items) s = norm_name(s);
        std::sort(items.begin(), items.end());
        items.erase(std::unique(items.begin(), items.end()), items.end());
        return items;
    };

    for (const auto& rp : root_packages) {
        const std::string rpn = norm_name(rp.name);
        const Package* found = nullptr;
        if (rp.version.has_value()) found = find_package(rpn, rp.version);
        if (!found) {
            for (const Package* cand : packages_by_name(rpn)) {
                if (!rp.source.has_value() || cand->source == *rp.source) {
                    found = cand;
                    break;
                }
            }
        }
        if (!found) return false;
        if (rp.source.has_value() && !(found->source == *rp.source)) return false;
        if (rp.version.has_value() && found->version != *rp.version) return false;

        std::vector<std::string> actual_deps;
        for (const auto& d : found->dependencies) actual_deps.push_back(d.name);
        if (normalize_set(rp.dependencies) != normalize_set(actual_deps)) return false;

        std::vector<std::string> actual_extras;
        for (const auto& [k, v] : found->optional_dependencies) actual_extras.push_back(k);
        if (normalize_set(rp.optional_dependencies) != normalize_set(actual_extras)) return false;

        std::vector<std::string> actual_groups;
        for (const auto& [k, v] : found->dev_dependencies) actual_groups.push_back(k);
        if (normalize_set(rp.dev_dependencies) != normalize_set(actual_groups)) return false;
    }

    return true;
}

// ============================================================================
// Lock: предпочтения preferences()
// ============================================================================

std::vector<LockPin> Lock::preferences() const {
    std::vector<LockPin> pins;
    pins.reserve(packages.size());
    for (const auto& pkg : packages) {
        LockPin pin;
        if (auto n = yv::PackageName::try_parse(pkg.name)) pin.name = *n;
        else pin.name = yv::PackageName(pkg.name);
        if (auto v = yv::Version::try_parse(pkg.version)) pin.version = *v;
        pin.source = pkg.source;
        pins.push_back(std::move(pin));
    }
    std::sort(pins.begin(), pins.end());
    return pins;
}

// ============================================================================
// LockPin
// ============================================================================

std::string LockPin::to_key() const {
    return name.as_str() + "@" + version.to_string() + "|" + std::string(source.kind_str()) +
           ":" + source.value;
}

std::strong_ordering LockPin::operator<=>(const LockPin& o) const {
    if (auto c = name <=> o.name; c != 0) return c;
    if (auto c = version <=> o.version; c != 0) return c;
    return source <=> o.source;
}

// ============================================================================
// Вспомогательные функции (operations.hpp)
// ============================================================================

bool package_has_extra(const Package& pkg, std::string_view extra) {
    const std::string ex = norm_name(extra);
    for (const auto& [k, v] : pkg.optional_dependencies) {
        if (norm_name(k) == ex) return true;
    }
    if (pkg.metadata.has_value()) {
        for (const auto& pe : pkg.metadata->provides_extras) {
            if (norm_name(pe) == ex) return true;
        }
    }
    return false;
}

bool package_has_dev_group(const Package& pkg, std::string_view group) {
    const std::string gr = norm_name(group);
    for (const auto& [k, v] : pkg.dev_dependencies) {
        if (norm_name(k) == gr) return true;
    }
    return false;
}

std::string package_cache_key(const Package& pkg) {
    std::ostringstream oss;
    oss << norm_name(pkg.name) << "@" << pkg.version << "|" << pkg.source.kind_str()
        << ":" << pkg.source.value;
    return oss.str();
}

} // namespace yv::lock
