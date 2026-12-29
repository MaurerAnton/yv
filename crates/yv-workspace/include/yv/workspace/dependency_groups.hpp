#pragma once

// yv-workspace: плоские группы зависимостей PEP 735 (порт uv-workspace::dependency_groups)
// Пространство имён: yv::workspace

#include "yv/normalize.hpp"
#include "yv/pep508.hpp"
#include "yv/pypi_types/conflicts.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace yv::workspace {

// ============================================================================
// DependencyGroupError
// ============================================================================

/// Ошибка разбора и развёртывания `[dependency-groups]` (PEP 735).
class DependencyGroupError : public std::runtime_error {
public:
    enum class Kind : uint8_t {
        GroupParseError,
        GroupNotFound,
        DevGroupInclude,
        DependencyGroupCycle,
        GroupIncludeDepthExceeded,
        DependencyObjectSpecifierNotSupported,
        SettingsGroupNotFound,
        SettingsDevGroupInclude,
    };

    Kind kind{Kind::GroupParseError};
    std::string package;
    std::string path;
    std::string group;
    std::string parent_group;
    std::string cycle_repr;
    std::string specifier_repr;

    DependencyGroupError(Kind k, std::string pkg, std::string file_path,
                         std::string msg, std::string grp = {},
                         std::string parent = {}, std::string cycle = {},
                         std::string spec = {})
        : std::runtime_error(format_message(pkg, file_path, msg))
        , kind(k)
        , package(std::move(pkg))
        , path(std::move(file_path))
        , group(std::move(grp))
        , parent_group(std::move(parent))
        , cycle_repr(std::move(cycle))
        , specifier_repr(std::move(spec)) {}

    static std::string format_message(const std::string& pkg,
                                      const std::string& file_path,
                                      const std::string& inner_msg) {
        std::string prefix;
        if (file_path.empty() && pkg.empty()) {
            prefix = "Project";
        } else if (file_path.empty() || file_path == ".") {
            prefix = "Project `" + pkg + "`";
        } else if (pkg.empty()) {
            prefix = "`" + file_path + "`";
        } else {
            prefix = "Project `" + pkg + " @ " + file_path + "`";
        }
        return prefix + " has malformed dependency groups: " + inner_msg;
    }
};

// ============================================================================
// Раскрытые (плоские) группы зависимостей
// ============================================================================

/// Максимальная глубина рекурсивного разворачивания `include-group`.
inline constexpr std::size_t MAX_GROUP_INCLUDE_DEPTH = 32;

/// Плоская группа зависимостей после раскрытия всех `include-group`.
struct FlatDependencyGroup {
    std::vector<Requirement> requirements;
    std::optional<VersionSpecifiers> requires_python;

    bool empty() const noexcept {
        return requirements.empty() && !requires_python.has_value();
    }
};

/// Набор раскрытых групп зависимостей проекта (упорядочен по `GroupName`).
class FlatDependencyGroups {
public:
    FlatDependencyGroups() = default;
    explicit FlatDependencyGroups(std::map<GroupName, FlatDependencyGroup> groups)
        : groups_(std::move(groups)) {}

    /// Собрать и развернуть все группы из разобранного `pyproject.toml`.
    /// Путь используется только для диагностики.
    static FlatDependencyGroups from_pyproject_toml(
        const std::string& path,
        const yv::pypi::DependencyGroups& groups,
        const std::optional<PackageName>& package_name = std::nullopt,
        const std::optional<std::vector<Requirement>>& legacy_dev_dependencies = std::nullopt,
        const std::map<GroupName, std::string>& settings_requires_python = {});

    /// Получить группу по имени (возвращает nullptr при отсутствии).
    const FlatDependencyGroup* get(const GroupName& group) const;

    /// Проверить наличие группы.
    bool contains(const GroupName& group) const;

    /// Вставить или заменить группу.
    void insert(GroupName name, FlatDependencyGroup group);

    bool empty() const noexcept { return groups_.empty(); }
    std::size_t size() const noexcept { return groups_.size(); }
    std::vector<GroupName> keys() const;

    const std::map<GroupName, FlatDependencyGroup>& iter() const noexcept { return groups_; }
    std::map<GroupName, FlatDependencyGroup>& iter_mut() noexcept { return groups_; }

private:
    std::map<GroupName, FlatDependencyGroup> groups_;
};

/// Форматировать цикл зависимостей в вид `a -> b -> c -> a`.
std::string format_dependency_group_cycle(const std::vector<GroupName>& cycle);

} // namespace yv::workspace
