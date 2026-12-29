#include "yv/configuration/target_triple.hpp"

#include <algorithm>

namespace yv::configuration {

// ============================================================
// Constraints
// ============================================================

Constraints Constraints::from_requirements(const std::vector<yv::Requirement>& requirements) {
    Constraints out;
    for (const auto& req : requirements) {
        // Пропускаем пустые ограничения без спецификатора версии.
        if (req.version_spec.has_value() && req.version_spec->is_empty()) {
            continue;
        }
        auto key = yv::PackageName::parse(req.name);
        yv::Requirement constraint = req;
        // Ограничения не зависят от extras исходного требования.
        constraint.extras.clear();
        out.entries[key].push_back(std::move(constraint));
    }
    return out;
}

std::optional<std::vector<yv::Requirement>> Constraints::get(
    const yv::PackageName& name) const {
    auto it = entries.find(name);
    if (it == entries.end()) return std::nullopt;
    return it->second;
}

std::vector<yv::Requirement> Constraints::requirements() const {
    std::vector<yv::Requirement> out;
    for (const auto& [name, reqs] : entries) {
        out.insert(out.end(), reqs.begin(), reqs.end());
    }
    return out;
}

std::vector<yv::Requirement> Constraints::apply(
    const std::vector<yv::Requirement>& requirements) const {
    std::vector<yv::Requirement> out;
    for (const auto& req : requirements) {
        out.push_back(req);
        auto pkg = yv::PackageName::try_parse(req.name);
        if (!pkg) continue;
        auto it = entries.find(*pkg);
        if (it == entries.end()) continue;
        for (const auto& constraint : it->second) {
            yv::Requirement applied = constraint;
            // Сохраняем условие маркера исходного требования, если оно задано.
            applied.marker.and_with(req.marker);
            out.push_back(std::move(applied));
        }
    }
    return out;
}

// ============================================================
// Overrides
// ============================================================

Overrides Overrides::from_requirements(std::vector<yv::Requirement> requirements) {
    Overrides out;
    out.global_requirements_list = std::move(requirements);
    return out;
}

Overrides Overrides::from_entries(std::vector<PackageOverride> entries) {
    Overrides out;
    out.scoped_overrides = std::move(entries);
    return out;
}

bool Overrides::has_scoped_package(const yv::PackageName& package) const noexcept {
    for (const auto& entry : scoped_overrides) {
        if (entry.package.name == package) return true;
    }
    return false;
}

bool Overrides::has_exact_scope(const yv::PackageName& package,
                                const yv::Version& version) const noexcept {
    for (const auto& entry : scoped_overrides) {
        if (entry.package.name == package && entry.package.version.has_value() &&
            *entry.package.version == version) {
            return true;
        }
    }
    return false;
}

std::vector<yv::Requirement> Overrides::apply_for_package(
    const std::optional<PackageTarget>& package,
    const std::vector<yv::Requirement>& requirements) const {
    std::vector<yv::Requirement> out;
    for (const auto& req : requirements) {
        bool overridden = false;
        // Глобальные переопределения заменяют требование по имени пакета.
        if (auto pkg = yv::PackageName::try_parse(req.name)) {
            for (const auto& ov : global_requirements_list) {
                if (auto ov_pkg = yv::PackageName::try_parse(ov.name); ov_pkg && *ov_pkg == *pkg) {
                    out.push_back(ov);
                    overridden = true;
                    break;
                }
            }
            // Привязанные к версии пакета переопределения применяются, если совпадает цель.
            if (!overridden && package.has_value()) {
                for (const auto& scoped : scoped_overrides) {
                    if (scoped.package.name != package->name) continue;
                    if (scoped.package.version.has_value() &&
                        (!package->version.has_value() ||
                         *scoped.package.version != *package->version)) {
                        continue;
                    }
                    for (const auto& ov : scoped.dependencies) {
                        if (auto ov_pkg = yv::PackageName::try_parse(ov.name);
                            ov_pkg && *ov_pkg == *pkg) {
                            out.push_back(ov);
                            overridden = true;
                            break;
                        }
                    }
                    if (overridden) break;
                }
            }
        }
        if (!overridden) {
            out.push_back(req);
        }
    }
    return out;
}

// ============================================================
// Excludes
// ============================================================

Excludes Excludes::from_entries(const std::vector<PackageExclusion>& entries) {
    Excludes out;
    for (const auto& entry : entries) {
        if (!entry.package.version.has_value()) {
            for (const auto& dep : entry.dependencies) {
                if (std::find(out.global.begin(), out.global.end(), dep) == out.global.end()) {
                    out.global.push_back(dep);
                }
            }
        } else {
            out.scoped.push_back(entry);
        }
    }
    return out;
}

bool Excludes::contains(const yv::PackageName& dependency) const noexcept {
    return std::find(global.begin(), global.end(), dependency) != global.end();
}

bool Excludes::contains_for(const yv::PackageName& package,
                            const yv::Version& version,
                            const yv::PackageName& dependency) const noexcept {
    // Версия-специфичное исключение переопределяет глобальное исключение.
    bool matched_scope = false;
    for (const auto& entry : scoped) {
        if (entry.package.name == package && entry.package.version.has_value() &&
            *entry.package.version == version) {
            matched_scope = true;
            if (std::find(entry.dependencies.begin(), entry.dependencies.end(), dependency) !=
                entry.dependencies.end()) {
                return true;
            }
            // Точная область версии уже учтена — она затеняет глобальную.
        }
    }
    if (matched_scope) return false;
    // Проверяем исключение без версии для конкретного пакета.
    for (const auto& entry : scoped) {
        if (entry.package.name == package && !entry.package.version.has_value()) {
            if (std::find(entry.dependencies.begin(), entry.dependencies.end(), dependency) !=
                entry.dependencies.end()) {
                return true;
            }
        }
    }
    return contains(dependency);
}

bool Excludes::has_scoped_package(const yv::PackageName& package) const noexcept {
    for (const auto& entry : scoped) {
        if (entry.package.name == package) return true;
    }
    return false;
}

// ============================================================
// NoSources
// ============================================================

NoSources NoSources::from_args(std::optional<bool> no_sources,
                               std::vector<yv::PackageName> no_sources_package) {
    if (no_sources.has_value()) {
        return *no_sources ? NoSources::all() : NoSources::none();
    }
    if (no_sources_package.empty()) {
        return NoSources::none();
    }
    return NoSources::from_packages(std::move(no_sources_package));
}

bool NoSources::for_package(const yv::PackageName& package) const noexcept {
    if (kind == Kind::All) return true;
    if (kind != Kind::Packages) return false;
    return std::find(packages.begin(), packages.end(), package) != packages.end();
}

NoSources NoSources::combine(const NoSources& other) const {
    if (kind == Kind::All || other.kind == Kind::All) return NoSources::all();
    if (kind == Kind::None) return other;
    if (other.kind == Kind::None) return *this;
    std::vector<yv::PackageName> merged = packages;
    merged.insert(merged.end(), other.packages.begin(), other.packages.end());
    return NoSources::from_packages(std::move(merged));
}

} // namespace yv::configuration
