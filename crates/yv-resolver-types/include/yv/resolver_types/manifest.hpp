#pragma once
// Manifest: манифест требований проекта (зависимости, constraints, overrides, excludes,
// preferences, lookahead, dependency_metadata, extras, groups)

#include "yv/distribution_types.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/resolver_types/options.hpp"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace yv::resolver {

/// Манифест зависимостей проекта (порт uv-resolver::Manifest)
struct Manifest {
    /// Прямые зависимости корневого проекта
    std::vector<yv::dist::Requirement> requirements;

    /// Ограничения версий (--constraint): не добавляют пакет, но сужают допустимые версии
    std::vector<yv::dist::Requirement> constraints;

    /// Переопределения (--override): заменяют все требования к пакету
    std::vector<yv::dist::Requirement> overrides;

    /// Исключённые пакеты (--exclude-package): полностью убираются из разрешения
    std::set<yv::PackageName> excludes;

    /// Зависимости-исключения (--override / --exclude-newer и т.п.)
    std::map<yv::PackageName, std::vector<yv::dist::Requirement>> dependency_metadata;

    /// Дополнительные метаданные пакетов (заранее известные метаданные из локальных проектов/URL)
    std::map<yv::PackageName, yv::dist::DependencyMetadata> known_metadata;

    /// Карта метаданных по конкретной версии пакета (загруженные заранее)
    std::map<yv::PackageName, std::map<yv::Version, yv::dist::DependencyMetadata>> version_metadata;

    /// Предпочтения из существующего lock-файла
    Preferences preferences;

    /// Установленные/выбранные версии Python
    PythonRequirement python_requirement;

    /// Активные extras корневого проекта
    std::vector<yv::ExtraName> extras;

    /// Активные группы зависимостей корневого проекта
    std::vector<yv::GroupName> groups;

    /// Последние предпочтительные версии (lookahead) для оптимизации выбора
    std::map<yv::PackageName, yv::Version> lookahead;

    /// Применить overrides к списку требований: если для имени пакета задано override,
    /// оно заменяет оригинальное требование
    std::vector<yv::dist::Requirement> apply_overrides(
        const std::vector<yv::dist::Requirement>& reqs) const;

    /// Проверить, исключён ли пакет
    bool is_excluded(const yv::PackageName& name) const noexcept {
        return excludes.contains(name);
    }

    /// Найти ограничение (constraint) для пакета (если есть)
    std::optional<yv::dist::Requirement> find_constraint(const yv::PackageName& name) const;

    /// Найти override для пакета (если есть)
    std::optional<yv::dist::Requirement> find_override(const yv::PackageName& name) const;
};

} // namespace yv::resolver
