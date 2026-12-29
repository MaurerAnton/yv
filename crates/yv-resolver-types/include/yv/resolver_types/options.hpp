#pragma once
// Параметры резолвинга, политики версий/пререлизов, PythonRequirement и Preferences

#include "yv/distribution_types.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/platform_tags.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace yv::resolver {

/// Стратегия выбора версий пакетов
enum class ResolutionMode : std::uint8_t {
    Highest,
    Lowest,
    LowestDirect,
};

/// Политика обработки пререлизных версий
enum class PrereleaseMode : std::uint8_t {
    Disallow,
    Allow,
    IfNecessary,
    Explicit,
    IfNecessaryOrExplicit,
};

/// Стратегия ветвления универсального резолвинга
enum class ForkStrategy : std::uint8_t {
    Fewest,
    ForkOnlyMarkers,
    RequiresPython,
};

/// Конфликт версий Python для разбиения на форки
struct ConflictPair {
    yv::Version min;
    yv::Version max;

    bool operator==(const ConflictPair&) const = default;
    bool operator<=>(const ConflictPair&) const = default;
};

using Conflicts = std::vector<std::pair<yv::PackageName, yv::PackageName>>;

/// Требование к версии Python в процессе резолвинга
struct PythonRequirement {
    std::optional<yv::Version> installed;
    std::optional<yv::Version> target;
    yv::dist::RequiresPython requires_python;

    /// Сужение диапазонов Python при ветвлении по версиям Python
    yv::VersionRanges range() const {
        if (!requires_python.is_empty()) {
            return requires_python.range();
        }
        if (target.has_value()) {
            return yv::VersionRanges::singleton(*target);
        }
        return yv::VersionRanges::full();
    }

    /// Сужение по нижней/верхней границе для маркера
    PythonRequirement narrow(const yv::VersionRanges& ranges) const {
        PythonRequirement next = *this;
        if (!ranges.is_empty()) {
            next.requires_python = yv::dist::RequiresPython(ranges.to_specifiers());
        }
        return next;
    }

    bool is_satisfied_by(const yv::Version& v) const {
        if (!requires_python.is_empty()) {
            return requires_python.is_satisfied_by(v);
        }
        return true;
    }
};

/// Предпочтение из существующего lock-файла (pinned version + source)
struct Preference {
    enum class Kind : std::uint8_t {
        Pinned,
        Unpinned,
    };

    Kind kind{Kind::Unpinned};
    yv::Version version;
    std::optional<yv::dist::RequirementSource> source;

    static Preference pinned(yv::Version ver,
                             std::optional<yv::dist::RequirementSource> src = std::nullopt) {
        Preference p;
        p.kind = Kind::Pinned;
        p.version = std::move(ver);
        p.source = std::move(src);
        return p;
    }

    static Preference unpinned() { return Preference{}; }

    bool is_pinned() const noexcept { return kind == Kind::Pinned; }
};

/// Коллекция предпочтений (из uv.lock) по именам пакетов
class Preferences {
public:
    void insert(yv::PackageName name, Preference pref) {
        map_.insert_or_assign(std::move(name), std::move(pref));
    }

    const Preference* get(const yv::PackageName& name) const noexcept {
        auto it = map_.find(name);
        return it == map_.end() ? nullptr : &it->second;
    }

    bool contains(const yv::PackageName& name) const noexcept {
        return map_.contains(name);
    }

    bool is_empty() const noexcept { return map_.empty(); }
    std::size_t size() const noexcept { return map_.size(); }
    const std::map<yv::PackageName, Preference>& entries() const noexcept { return map_; }

private:
    std::map<yv::PackageName, Preference> map_;
};

/// Полная конфигурация резолвера (аналог ResolverOptions в uv)
struct ResolverOptions {
    ResolutionMode resolution_mode{ResolutionMode::Highest};
    PrereleaseMode prerelease_mode{PrereleaseMode::IfNecessary};
    ForkStrategy fork_strategy{ForkStrategy::Fewest};
    std::optional<yv::dist::ExcludeNewer> exclude_newer;
    bool universal{true};
    bool allow_prereleases{false};
    bool no_deps{false};
    bool emit_hashes{false};
    PythonRequirement python_requirement;
    std::vector<yv::tags::PlatformTag> tags;
    std::optional<yv::MarkerEnvironment> marker_env;
    Conflicts conflicts;

    /// Привести эффективную политику пререлизов с учётом флага allow_prereleases
    PrereleaseMode effective_prerelease_mode() const noexcept {
        if (allow_prereleases && prerelease_mode == PrereleaseMode::IfNecessary) {
            return PrereleaseMode::Allow;
        }
        return prerelease_mode;
    }
};

} // namespace yv::resolver
