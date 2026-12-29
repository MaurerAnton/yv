#pragma once

// yv-pypi-types: конфликты групп/extra, поддерживаемые окружения и окружение маркеров резолвера
// Порт uv-pypi-types::{conflicts, supported_environments, marker_environment, dependency_groups}
// Пространство имён: yv::pypi

#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

namespace yv::pypi {

// ============================================================================
// DependencyGroupSpecifier / DependencyGroups
// ============================================================================

/// Спецификатор группы зависимостей (PEP 735: `{include-group = "..."}` или строка требования).
struct DependencyGroupSpecifier {
    enum class Kind : uint8_t {
        IncludeGroup,
        Requirement,
    };

    Kind kind{Kind::IncludeGroup};
    std::string include_group;
    std::string requirement_str;

    static DependencyGroupSpecifier include(std::string group_name) {
        DependencyGroupSpecifier s;
        s.kind = Kind::IncludeGroup;
        s.include_group = std::move(group_name);
        return s;
    }

    static DependencyGroupSpecifier requirement(std::string req) {
        DependencyGroupSpecifier s;
        s.kind = Kind::Requirement;
        s.requirement_str = std::move(req);
        return s;
    }

    bool operator==(const DependencyGroupSpecifier&) const = default;
};

/// Набор групп зависимостей проекта.
struct DependencyGroups {
    std::vector<std::pair<GroupName, std::vector<DependencyGroupSpecifier>>> entries;

    bool empty() const noexcept { return entries.empty(); }
    std::size_t size() const noexcept { return entries.size(); }

    std::vector<GroupName> keys() const {
        std::vector<GroupName> out;
        out.reserve(entries.size());
        for (const auto& [k, _] : entries) out.push_back(k);
        return out;
    }

    const std::vector<DependencyGroupSpecifier>* get(const GroupName& name) const {
        for (const auto& [k, v] : entries) {
            if (k == name) return &v;
        }
        return nullptr;
    }

    /// Разобрать таблицу `[dependency-groups]` из `pyproject.toml`.
    static DependencyGroups from_pyproject_toml(std::string_view content);

    bool operator==(const DependencyGroups&) const = default;
};

// ============================================================================
// Conflicts ([tool.uv.conflicts])
// ============================================================================

/// Вид конфликтующего элемента: extra или dependency group.
struct ConflictKind {
    enum class Kind : uint8_t { Extra, Group };

    Kind kind{Kind::Extra};
    ExtraName extra;
    GroupName group;

    static ConflictKind make_extra(ExtraName e) {
        ConflictKind k;
        k.kind = Kind::Extra;
        k.extra = std::move(e);
        return k;
    }

    static ConflictKind make_group(GroupName g) {
        ConflictKind k;
        k.kind = Kind::Group;
        k.group = std::move(g);
        return k;
    }

    bool is_extra() const noexcept { return kind == Kind::Extra; }
    bool is_group() const noexcept { return kind == Kind::Group; }

    std::string to_string() const {
        if (kind == Kind::Group) {
            return "group:" + group.as_str();
        }
        return "extra:" + extra.as_str();
    }

    std::strong_ordering operator<=>(const ConflictKind& o) const {
        if (kind != o.kind) return kind <=> o.kind;
        return is_extra() ? (extra <=> o.extra) : (group <=> o.group);
    }
    bool operator==(const ConflictKind&) const = default;
};

/// Пара (пакет, extra|group), участвующая в конфликте.
struct ConflictItem {
    PackageName package;
    ConflictKind kind;

    ConflictItem() = default;
    ConflictItem(PackageName pkg, ConflictKind k)
        : package(std::move(pkg)), kind(std::move(k)) {}

    static ConflictItem make_extra(PackageName pkg, ExtraName extra) {
        return ConflictItem(std::move(pkg), ConflictKind::make_extra(std::move(extra)));
    }

    static ConflictItem make_group(PackageName pkg, GroupName group) {
        return ConflictItem(std::move(pkg), ConflictKind::make_group(std::move(group)));
    }

    const PackageName& pkg() const noexcept { return package; }
    const ConflictKind& conflict_kind() const noexcept { return kind; }

    std::string to_string() const {
        return package.as_str() + "[" + kind.to_string() + "]";
    }

    std::strong_ordering operator<=>(const ConflictItem& o) const {
        if (auto c = package <=> o.package; c != 0) return c;
        return kind <=> o.kind;
    }
    bool operator==(const ConflictItem&) const = default;
};

/// Набор конфликтующих между собой элементов.
class ConflictSet {
public:
    ConflictSet() = default;
    explicit ConflictSet(std::vector<ConflictItem> items) {
        for (auto& item : items) set_.insert(std::move(item));
    }

    bool empty() const noexcept { return set_.empty(); }
    bool is_empty() const noexcept { return set_.empty(); }
    std::size_t len() const noexcept { return set_.size(); }
    std::size_t size() const noexcept { return set_.size(); }

    void push(ConflictItem item) { set_.insert(std::move(item)); }

    bool contains(const PackageName& package, const ConflictKind& kind) const {
        ConflictItem target(package, kind);
        return set_.find(target) != set_.end();
    }

    bool contains_item(const ConflictItem& item) const {
        return set_.find(item) != set_.end();
    }

    /// Заменить один элемент другим, вернув новый ConflictSet.
    ConflictSet replaced_item(const ConflictItem& old_item,
                              const ConflictItem& new_item) const {
        ConflictSet out = *this;
        out.set_.erase(old_item);
        out.set_.insert(new_item);
        return out;
    }

    const std::set<ConflictItem>& iter() const noexcept { return set_; }

    bool operator==(const ConflictSet&) const = default;
    std::strong_ordering operator<=>(const ConflictSet& o) const {
        return set_ <=> o.set_;
    }

private:
    std::set<ConflictItem> set_;
};

/// Список наборов конфликтов, заданных пользователем в `[tool.uv.conflicts]`.
class Conflicts {
public:
    Conflicts() = default;
    explicit Conflicts(std::vector<ConflictSet> sets) : sets_(std::move(sets)) {}

    static Conflicts empty() { return Conflicts{}; }

    bool empty() const noexcept { return sets_.empty(); }
    bool is_empty() const noexcept { return sets_.empty(); }
    std::size_t len() const noexcept { return sets_.size(); }
    std::size_t size() const noexcept { return sets_.size(); }

    void push(ConflictSet set) { sets_.push_back(std::move(set)); }
    void append(Conflicts& other) {
        sets_.insert(sets_.end(),
                     std::make_move_iterator(other.sets_.begin()),
                     std::make_move_iterator(other.sets_.end()));
        other.sets_.clear();
    }

    const std::vector<ConflictSet>& iter() const noexcept { return sets_; }
    std::vector<ConflictSet>::const_iterator begin() const noexcept { return sets_.begin(); }
    std::vector<ConflictSet>::const_iterator end() const noexcept { return sets_.end(); }

    bool contains(const PackageName& package, const ConflictKind& kind) const {
        for (const auto& set : sets_) {
            if (set.contains(package, kind)) return true;
        }
        return false;
    }

    /// Развернуть транзитивные включения групп (`{include-group = "..."}`), породив
    /// все дополнительные ConflictSet (порт `expand_transitive_group_includes`).
    void expand_transitive_group_includes(const PackageName& package,
                                          const DependencyGroups& groups);

    /// Разбор таблицы `[tool.uv.conflicts]` из `pyproject.toml`.
    static Conflicts parse_toml_table(std::string_view toml_content);

    nlohmann::json to_json() const;
    static Conflicts from_json(const nlohmann::json& j);

    bool operator==(const Conflicts&) const = default;

private:
    std::vector<ConflictSet> sets_;
};

// ============================================================================
// SupportedEnvironments
// ============================================================================

/// Список поддерживаемых маркерных окружений (`environments` в pyproject.toml / uv.lock).
struct SupportedEnvironments {
    std::vector<MarkerTree> markers;

    SupportedEnvironments() = default;
    explicit SupportedEnvironments(std::vector<MarkerTree> m)
        : markers(std::move(m)) {}

    static SupportedEnvironments from_markers(std::vector<MarkerTree> m) {
        return SupportedEnvironments(std::move(m));
    }

    const std::vector<MarkerTree>& as_markers() const noexcept { return markers; }
    std::vector<MarkerTree> into_markers() const { return markers; }

    bool empty() const noexcept { return markers.empty(); }
    bool is_empty() const noexcept { return markers.empty(); }
    std::size_t size() const noexcept { return markers.size(); }

    std::vector<MarkerTree>::const_iterator begin() const noexcept { return markers.begin(); }
    std::vector<MarkerTree>::const_iterator end() const noexcept { return markers.end(); }

    static SupportedEnvironments from_json(const nlohmann::json& j);
    nlohmann::json to_json() const;

    bool operator==(const SupportedEnvironments&) const = default;
};

// ============================================================================
// ResolverMarkerEnvironment
// ============================================================================

/// Сериализуемое и хешируемое окружение маркеров для резолвера.
struct ResolverMarkerEnvironment {
    std::string implementation_name;
    std::string implementation_version;
    std::string os_name;
    std::string platform_machine;
    std::string platform_python_implementation;
    std::string platform_release;
    std::string platform_system;
    std::string platform_version;
    std::string python_full_version;
    std::string python_version;
    std::string sys_platform;

    ResolverMarkerEnvironment() = default;

    /// Построить из `yv::MarkerEnvironment`.
    static ResolverMarkerEnvironment from_marker_environment(const MarkerEnvironment& env);

    /// Преобразовать в `yv::MarkerEnvironment`.
    std::optional<MarkerEnvironment> to_marker_environment() const;

    /// Получить строковый ключ кеша (стабильный детерминированный отпечаток).
    std::string cache_key() const;

    nlohmann::json to_json() const;
    static ResolverMarkerEnvironment from_json(const nlohmann::json& j);

    bool operator==(const ResolverMarkerEnvironment&) const = default;
};

} // namespace yv::pypi
