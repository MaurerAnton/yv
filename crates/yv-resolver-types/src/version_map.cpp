// Реализация VersionMap: фильтрация, приоритизация и выбор версий по политикам
// ResolutionMode, PrereleaseMode, yanked, ExcludeNewer и requires-python

#include "yv/resolver_types/version_map.hpp"

#include <algorithm>
#include <limits>

namespace yv::resolver {

namespace {

/// Проверка, является ли версия пререлизной (pre/dev)
bool is_prerelease_version(const yv::Version& v) {
    return v.any_prerelease();
}

/// Проверка, запрашивает ли диапазон явные пререлизные границы (например, >=1.0a1 или ==2.0b1)
bool ranges_explicitly_allow_prereleases(const yv::VersionRanges& allowed) {
    for (const auto& seg : allowed.segments()) {
        if (seg.lower.version.has_value() && seg.lower.version->any_prerelease()) {
            return true;
        }
        if (seg.upper.version.has_value() && seg.upper.version->any_prerelease()) {
            return true;
        }
    }
    return false;
}

/// Проверка, является ли диапазон точным pin (единственная версия)
bool is_exact_pin(const yv::VersionRanges& allowed) {
    return allowed.only_version().has_value();
}

} // namespace

std::vector<yv::Version> VersionMap::candidate_versions(
    const yv::VersionRanges& allowed,
    const PythonRequirement& python_req,
    const ResolverOptions& options,
    bool is_direct_dependency,
    bool allow_yanked_fallback,
    const std::optional<yv::Version>& pinned_version) const {

    // Собираем все версии, удовлетворяющие базовым ограничениям (allowed, requires-python, exclude-newer)
    // и отдельно те, что помечены как yanked.
    std::vector<yv::Version> stable_candidates;
    std::vector<yv::Version> prerelease_candidates;
    std::vector<yv::Version> yanked_candidates;

    for (const auto& [ver, entry] : entries_) {
        if (!allowed.contains(ver)) {
            continue;
        }
        if (!entry.is_available(yv::PackageName(""), python_req, options.exclude_newer)) {
            continue;
        }

        // Если версия yanked:
        // 1) При наличии pinned_version от lock-файла — разрешаем, если совпадает.
        // 2) Если диапазон точно фиксирует эту версию (==v) — разрешаем.
        // 3) Если allow_yanked_fallback — складываем в резервный список.
        if (entry.yanked) {
            const bool pinned_match = pinned_version.has_value() && (*pinned_version == ver);
            const bool exact_match = is_exact_pin(allowed);
            if (pinned_match || exact_match || allow_yanked_fallback) {
                yanked_candidates.push_back(ver);
            }
            continue;
        }

        if (is_prerelease_version(ver)) {
            prerelease_candidates.push_back(ver);
        } else {
            stable_candidates.push_back(ver);
        }
    }

    // Сортировка по возрастанию версий для удобства
    std::sort(stable_candidates.begin(), stable_candidates.end());
    std::sort(prerelease_candidates.begin(), prerelease_candidates.end());
    std::sort(yanked_candidates.begin(), yanked_candidates.end());

    // Определение режима выбора порядка
    const ResolutionMode mode = options.resolution_mode;
    const bool prefer_lowest =
        (mode == ResolutionMode::Lowest) ||
        (mode == ResolutionMode::LowestDirect && is_direct_dependency);

    if (prefer_lowest) {
        std::reverse(stable_candidates.begin(), stable_candidates.end());
        std::reverse(prerelease_candidates.begin(), prerelease_candidates.end());
        std::reverse(yanked_candidates.begin(), yanked_candidates.end());
    }

    // Если задано предпочтение из lock-файла и оно присутствует среди стабильных/пререлизных,
    // ставим его первым (если оно не yanked).
    if (pinned_version.has_value()) {
        auto promote = [&](std::vector<yv::Version>& vec) {
            auto it = std::find(vec.begin(), vec.end(), *pinned_version);
            if (it != vec.end() && it != vec.begin()) {
                yv::Version v = *it;
                vec.erase(it);
                vec.insert(vec.begin(), v);
            }
        };
        // Предпочтение из lock-файла проверяем в начале только если нет более новой? В uv
        // предпочтение (preference) ставит зафиксированную версию в начало списка среди допустимых.
        promote(stable_candidates);
        promote(prerelease_candidates);
    }

    std::vector<yv::Version> result;
    result.reserve(stable_candidates.size() + prerelease_candidates.size() + yanked_candidates.size());

    const PrereleaseMode pre_mode = options.effective_prerelease_mode();

    switch (pre_mode) {
    case PrereleaseMode::Disallow: {
        // При Disallow допускаем пререлизы ТОЛЬКО если диапазон точно фиксирует один пререлиз
        // (например, ==1.0a1) — стандартное поведение pip/uv для явного указания.
        result.insert(result.end(), stable_candidates.begin(), stable_candidates.end());
        if (result.empty() && is_exact_pin(allowed)) {
            result.insert(result.end(), prerelease_candidates.begin(), prerelease_candidates.end());
        }
        break;
    }
    case PrereleaseMode::Allow: {
        // Объединяем стабильные и пререлизные с сохранением порядкового режима
        if (prefer_lowest) {
            std::vector<yv::Version> all;
            all.reserve(stable_candidates.size() + prerelease_candidates.size());
            all.insert(all.end(), stable_candidates.begin(), stable_candidates.end());
            all.insert(all.end(), prerelease_candidates.begin(), prerelease_candidates.end());
            std::sort(all.begin(), all.end(), std::greater<>());
            result = std::move(all);
        } else {
            std::vector<yv::Version> all;
            all.reserve(stable_candidates.size() + prerelease_candidates.size());
            all.insert(all.end(), stable_candidates.begin(), stable_candidates.end());
            all.insert(all.end(), prerelease_candidates.begin(), prerelease_candidates.end());
            std::sort(all.begin(), all.end());
            result = std::move(all);
        }
        break;
    }
    case PrereleaseMode::IfNecessary: {
        // Стабильные в приоритете; пререлизы используются только если стабильных нет
        result.insert(result.end(), stable_candidates.begin(), stable_candidates.end());
        if (result.empty()) {
            result.insert(result.end(), prerelease_candidates.begin(), prerelease_candidates.end());
        }
        break;
    }
    case PrereleaseMode::Explicit: {
        // Пререлизы разрешены только если явно указаны в спецификаторе или pin
        result.insert(result.end(), stable_candidates.begin(), stable_candidates.end());
        if (ranges_explicitly_allow_prereleases(allowed) ||
            (pinned_version.has_value() && pinned_version->any_prerelease())) {
            result.insert(result.end(), prerelease_candidates.begin(), prerelease_candidates.end());
        }
        break;
    }
    case PrereleaseMode::IfNecessaryOrExplicit: {
        // Стабильные в приоритете; если ни одной стабильной нет или есть явное указание в диапазоне
        result.insert(result.end(), stable_candidates.begin(), stable_candidates.end());
        if (result.empty() || ranges_explicitly_allow_prereleases(allowed)) {
            result.insert(result.end(), prerelease_candidates.begin(), prerelease_candidates.end());
        }
        break;
    }
    }

    // Если нет обычных кандидатов — используем yanked (если разрешено)
    if (result.empty() && allow_yanked_fallback) {
        result.insert(result.end(), yanked_candidates.begin(), yanked_candidates.end());
    }

    return result;
}

std::optional<yv::Version> VersionMap::choose_version(
    const yv::VersionRanges& allowed,
    const PythonRequirement& python_req,
    const ResolverOptions& options,
    bool is_direct_dependency,
    bool allow_yanked_fallback,
    const std::optional<yv::Version>& pinned_version) const {

    auto candidates = candidate_versions(allowed, python_req, options,
                                         is_direct_dependency, allow_yanked_fallback, pinned_version);
    if (candidates.empty()) {
        return std::nullopt;
    }
    return candidates.front();
}

} // namespace yv::resolver
