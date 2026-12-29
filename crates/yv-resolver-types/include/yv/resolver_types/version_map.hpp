#pragma once
// VersionMap: карта доступных версий пакета с учётом yanked, requires-python, prerelease и режимов резолвинга

#include "yv/distribution_types.hpp"
#include "yv/pep440.hpp"
#include "yv/resolver_types/options.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace yv::resolver {

/// Запись метаданных конкретной версии пакета
struct VersionMapEntry {
    yv::dist::PrioritizedDist prioritized_dist;
    std::optional<yv::dist::DependencyMetadata> metadata;
    bool yanked{false};
    std::string yanked_reason;
    yv::dist::RequiresPython requires_python;
    std::vector<std::string> hashes;
    std::optional<yv::dist::ExcludeNewer::TimePoint> upload_time;

    bool is_available(const yv::PackageName& package_name,
                      const PythonRequirement& py,
                      const std::optional<yv::dist::ExcludeNewer>& exclude_newer = std::nullopt) const {
        // Проверка requires-python
        if (!requires_python.is_empty() && !py.range().is_empty()) {
            if (requires_python.range().intersection(py.range()).is_empty()) {
                return false;
            }
        }
        // Проверка exclude-newer по времени загрузки
        if (exclude_newer.has_value() && upload_time.has_value()) {
            if (exclude_newer->is_excluded(package_name, upload_time)) {
                return false;
            }
        }
        return true;
    }
};

/// Карта версий одного пакета (yv::Version -> VersionMapEntry)
class VersionMap {
public:
    VersionMap() = default;
    explicit VersionMap(std::map<yv::Version, VersionMapEntry> entries)
        : entries_(std::move(entries)) {}

    void insert(const yv::Version& version, VersionMapEntry entry) {
        entries_.insert_or_assign(version, std::move(entry));
    }

    bool empty() const noexcept { return entries_.empty(); }
    std::size_t size() const noexcept { return entries_.size(); }

    const std::map<yv::Version, VersionMapEntry>& entries() const noexcept { return entries_; }

    const VersionMapEntry* find(const yv::Version& version) const noexcept {
        auto it = entries_.find(version);
        return it == entries_.end() ? nullptr : &it->second;
    }

    /// Доступные версии в порядке предпочтения с учётом:
    /// - ResolutionMode (Highest / Lowest / LowestDirect)
    /// - PrereleaseMode (Disallow / Allow / IfNecessary / Explicit / IfNecessaryOrExplicit)
    /// - ExcludeNewer
    /// - yanked (исключаются, если только не запрошена точная версия pin)
    /// - диапазона ограничений VersionRanges
    std::vector<yv::Version> candidate_versions(
        const yv::VersionRanges& allowed,
        const PythonRequirement& python_req,
        const ResolverOptions& options,
        bool is_direct_dependency = false,
        bool allow_yanked_fallback = false,
        const std::optional<yv::Version>& pinned_version = std::nullopt) const;

    /// Найти наиболее подходящую версию (или nullopt, если кандидатов нет)
    std::optional<yv::Version> choose_version(
        const yv::VersionRanges& allowed,
        const PythonRequirement& python_req,
        const ResolverOptions& options,
        bool is_direct_dependency = false,
        bool allow_yanked_fallback = false,
        const std::optional<yv::Version>& pinned_version = std::nullopt) const;

private:
    std::map<yv::Version, VersionMapEntry> entries_;
};

} // namespace yv::resolver
