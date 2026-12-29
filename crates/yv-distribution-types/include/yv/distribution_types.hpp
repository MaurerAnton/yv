#pragma once

// yv-distribution-types: зонтичный заголовок порта uv-distribution-types 0.14.0.
// Сохраняет обратную совместимость с yv::dist::* и экспортирует модульные разбиения:
//   - yv/distribution_types/id.hpp         (DistributionId, ResourceId, PackageId, VersionId)
//   - yv/distribution_types/index.hpp      (IndexUrl, IndexName, Index, IndexLocations, PipIndex)
//   - yv/distribution_types/file.hpp       (FileLocation, File, ExcludeNewer, HashPolicy)
//   - yv/distribution_types/dist.hpp       (BuiltDist, SourceDist, Dist, PrioritizedDist, ...)
//   - yv/distribution_types/installed.hpp  (InstalledDist, CachedDist, ResolvedDist)
//   - yv/distribution_types/resolution.hpp (ConfigSettings, BuildInfo, RequiresPython, Requirement, Resolution)

#include "yv/distribution_types/id.hpp"
#include "yv/distribution_types/index.hpp"
#include "yv/distribution_types/file.hpp"
#include "yv/distribution_types/dist.hpp"
#include "yv/distribution_types/installed.hpp"
#include "yv/distribution_types/resolution.hpp"

#include <string_view>

namespace yv::dist {

// ============================================================
// Origin — источник дистрибутива (совместимость со старым API)
// ============================================================

enum class Origin : std::uint8_t {
    Registry,
    DirectUrl,
    Local,
    Git,
    Workspace,
};

inline std::string_view origin_str(Origin o) noexcept {
    switch (o) {
        case Origin::Registry:  return "registry";
        case Origin::DirectUrl: return "direct-url";
        case Origin::Local:     return "local";
        case Origin::Git:       return "git";
        case Origin::Workspace: return "workspace";
    }
    return "?";
}

} // namespace yv::dist
