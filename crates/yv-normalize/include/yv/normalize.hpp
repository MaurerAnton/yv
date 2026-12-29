#pragma once
// yv-normalize: нормализация и валидация имён пакетов, extras, групп и вариантов.
// 1:1 порт upstream crates/uv-normalize (PEP 503 / PEP 685 / PEP 735 / PEP 825).

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace yv {

// ============================================================================
// Ошибки валидации имён
// ============================================================================

/// Ошибка недопустимого имени пакета, extra или dependency group.
class InvalidNameError : public std::runtime_error {
public:
    explicit InvalidNameError(std::string invalid_name);

    const std::string& name() const noexcept { return invalid_name_; }

private:
    std::string invalid_name_;
};

/// Ошибка пути `--group`: должен заканчиваться на `pyproject.toml`.
class InvalidPipGroupPathError : public std::runtime_error {
public:
    explicit InvalidPipGroupPathError(std::string bad_path);

    const std::string& path() const noexcept { return bad_path_; }

private:
    std::string bad_path_;
};

/// Обобщённая ошибка разбора `PipGroupName`.
class InvalidPipGroupError : public std::runtime_error {
public:
    enum class Kind : uint8_t { Name, Path };

    explicit InvalidPipGroupError(const InvalidNameError& e);
    explicit InvalidPipGroupError(const InvalidPipGroupPathError& e);

    Kind kind() const noexcept { return kind_; }

private:
    Kind kind_;
};

/// Ошибка недопустимого компонента PEP 825 wheel variant.
class InvalidVariantComponent : public std::runtime_error {
public:
    enum class Kind : uint8_t { InvalidNamespace, InvalidFeature, InvalidValue };

    InvalidVariantComponent(Kind kind, std::string value);

    Kind kind() const noexcept { return kind_; }
    const std::string& value() const noexcept { return value_; }

private:
    Kind kind_;
    std::string value_;
};

// ============================================================================
// Функции нормализации и валидации по PEP 503
// ============================================================================

/// Проверить, является ли строка валидным PEP 503 именем пакета/extra/группы.
/// Допустимые символы: ASCII буквы, цифры, `-`, `_`, `.`.
/// Имя должно начинаться и заканчиваться буквой или цифрой.
bool is_valid_name(std::string_view name) noexcept;

/// Проверить, является ли имя уже нормализованным (lowercase, только `-`, без серий `--`).
/// Бросает InvalidNameError, если имя невалидно.
bool is_normalized_name(std::string_view name);

/// Валидировать и нормализовать имя по PEP 503.
/// Бросает InvalidNameError, если имя невалидно.
std::string validate_and_normalize(std::string_view name);

// ============================================================================
// PackageName
// ============================================================================

/// Нормализованное имя Python-пакета (PEP 503).
///
/// Для обратной совместимости конструктор `PackageName(std::string)` нормализует
/// произвольную строку без исключения (включая пустую). Для строгой проверки
/// используйте `PackageName::parse` / `PackageName::try_parse`.
class PackageName {
public:
    PackageName() = default;

    /// Конструктор обратной совместимости: сохраняет `raw_` и нормализует `normalized_`.
    explicit PackageName(std::string raw);

    /// Строгий разбор и валидация имени по PEP 503.
    static PackageName parse(std::string_view name);
    static std::optional<PackageName> try_parse(std::string_view name) noexcept;
    static bool is_valid(std::string_view name) noexcept { return is_valid_name(name); }

    /// Нормализовать строку имени (PEP 503). Бросает InvalidNameError при невалидном имени.
    static std::string normalize(std::string_view name);

    /// Исходная строка, переданная пользователем (если задана).
    const std::string& raw() const noexcept { return raw_; }
    /// Нормализованное имя пакета.
    const std::string& normalized() const noexcept { return normalized_; }
    /// Нормализованное имя пакета как строковое представление.
    const std::string& as_str() const noexcept { return normalized_; }

    /// Имя для каталога `.dist-info` (PEP 427): дефисы заменяются на подчёркивания.
    std::string as_dist_info_name() const;

    bool empty() const noexcept { return normalized_.empty(); }
    std::size_t size() const noexcept { return normalized_.size(); }

    std::string_view view() const noexcept { return normalized_; }

    auto operator<=>(const PackageName& other) const noexcept {
        return normalized_ <=> other.normalized_;
    }
    bool operator==(const PackageName& other) const noexcept {
        return normalized_ == other.normalized_;
    }

    friend bool operator==(const PackageName& a, std::string_view b) noexcept {
        return a.normalized_ == b;
    }
    friend bool operator==(const PackageName& a, const std::string& b) noexcept {
        return a.normalized_ == b;
    }
    friend bool operator==(const PackageName& a, const char* b) noexcept {
        return b != nullptr && a.normalized_ == b;
    }

    struct Hash {
        std::size_t operator()(const PackageName& n) const noexcept {
            return std::hash<std::string>{}(n.normalized_);
        }
    };

private:
    struct ValidatedTag {};
    PackageName(ValidatedTag, std::string normalized)
        : raw_(normalized), normalized_(std::move(normalized)) {}

    std::string raw_;
    std::string normalized_;
};

// ============================================================================
// ExtraName
// ============================================================================

/// Нормализованное имя extra-зависимости (PEP 685 / PEP 503).
class ExtraName {
public:
    ExtraName() = default;

    /// Конструктор обратной совместимости с нормализацией.
    explicit ExtraName(std::string raw)
        : raw_(std::move(raw)), normalized_(PackageName::normalize(raw_)) {}

    static ExtraName parse(std::string_view name);
    static std::optional<ExtraName> try_parse(std::string_view name) noexcept;
    static bool is_valid(std::string_view name) noexcept { return is_valid_name(name); }

    const std::string& raw() const noexcept { return raw_; }
    const std::string& normalized() const noexcept { return normalized_; }
    const std::string& as_str() const noexcept { return normalized_; }
    std::string as_dist_info_name() const;

    bool empty() const noexcept { return normalized_.empty(); }
    std::size_t size() const noexcept { return normalized_.size(); }

    std::string_view view() const noexcept { return normalized_; }

    auto operator<=>(const ExtraName& other) const noexcept {
        return normalized_ <=> other.normalized_;
    }
    bool operator==(const ExtraName& other) const noexcept = default;

    friend bool operator==(const ExtraName& a, std::string_view b) noexcept {
        return a.normalized_ == b;
    }
    friend bool operator==(const ExtraName& a, const std::string& b) noexcept {
        return a.normalized_ == b;
    }
    friend bool operator==(const ExtraName& a, const char* b) noexcept {
        return b != nullptr && a.normalized_ == b;
    }

    struct Hash {
        std::size_t operator()(const ExtraName& n) const noexcept {
            return std::hash<std::string>{}(n.normalized_);
        }
    };

private:
    struct ValidatedTag {};
    ExtraName(ValidatedTag, std::string normalized)
        : raw_(normalized), normalized_(std::move(normalized)) {}

    std::string raw_;
    std::string normalized_;
};

// ============================================================================
// GroupName / PipGroupName / DEV_DEPENDENCIES / DefaultExtras / DefaultGroups
// ============================================================================

/// Нормализованное имя группы зависимостей (PEP 735).
class GroupName {
public:
    GroupName() = default;

    /// Конструктор обратной совместимости с нормализацией.
    explicit GroupName(std::string raw)
        : raw_(std::move(raw)), normalized_(PackageName::normalize(raw_)) {}

    static GroupName parse(std::string_view name);
    static std::optional<GroupName> try_parse(std::string_view name) noexcept;
    static bool is_valid(std::string_view name) noexcept { return is_valid_name(name); }

    const std::string& raw() const noexcept { return raw_; }
    const std::string& normalized() const noexcept { return normalized_; }
    const std::string& as_str() const noexcept { return normalized_; }
    std::string as_dist_info_name() const;

    bool empty() const noexcept { return normalized_.empty(); }
    std::size_t size() const noexcept { return normalized_.size(); }

    std::string_view view() const noexcept { return normalized_; }

    auto operator<=>(const GroupName& other) const noexcept {
        return normalized_ <=> other.normalized_;
    }
    bool operator==(const GroupName& other) const noexcept = default;

    friend bool operator==(const GroupName& a, std::string_view b) noexcept {
        return a.normalized_ == b;
    }
    friend bool operator==(const GroupName& a, const std::string& b) noexcept {
        return a.normalized_ == b;
    }
    friend bool operator==(const GroupName& a, const char* b) noexcept {
        return b != nullptr && a.normalized_ == b;
    }

    struct Hash {
        std::size_t operator()(const GroupName& n) const noexcept {
            return std::hash<std::string>{}(n.normalized_);
        }
    };

private:
    struct ValidatedTag {};
    GroupName(ValidatedTag, std::string normalized)
        : raw_(normalized), normalized_(std::move(normalized)) {}

    std::string raw_;
    std::string normalized_;
};

/// Имя группы зависимостей по умолчанию (`dev`).
inline const GroupName DEV_DEPENDENCIES = GroupName::parse("dev");

/// Pip-совместимый вариант GroupName: `<groupname>` или `<path>:<groupname>`.
/// Если `<path>` опущен, подразумевается `pyproject.toml`.
struct PipGroupName {
    std::optional<std::filesystem::path> path;
    GroupName name;

    static PipGroupName parse(std::string_view path_and_name);
    static std::optional<PipGroupName> try_parse(std::string_view path_and_name) noexcept;

    std::string to_string() const;

    auto operator<=>(const PipGroupName& other) const = default;
    bool operator==(const PipGroupName& other) const = default;
};

/// Либо литерал "all", либо список extras по умолчанию.
class DefaultExtras {
public:
    enum class Kind : uint8_t { All, List };

    DefaultExtras() : kind_(Kind::List) {}
    explicit DefaultExtras(Kind k, std::vector<ExtraName> extras = {})
        : kind_(k), extras_(std::move(extras)) {}

    static DefaultExtras all() { return DefaultExtras(Kind::All); }
    static DefaultExtras list(std::vector<ExtraName> extras) {
        return DefaultExtras(Kind::List, std::move(extras));
    }

    Kind kind() const noexcept { return kind_; }
    bool is_all() const noexcept { return kind_ == Kind::All; }
    bool is_list() const noexcept { return kind_ == Kind::List; }
    const std::vector<ExtraName>& extras() const noexcept { return extras_; }

    std::string to_string() const;

    auto operator<=>(const DefaultExtras& other) const = default;
    bool operator==(const DefaultExtras& other) const = default;

private:
    Kind kind_{Kind::List};
    std::vector<ExtraName> extras_;
};

/// Либо литерал "all", либо список групп по умолчанию.
class DefaultGroups {
public:
    enum class Kind : uint8_t { All, List };

    DefaultGroups() : kind_(Kind::List) {}
    explicit DefaultGroups(Kind k, std::vector<GroupName> groups = {})
        : kind_(k), groups_(std::move(groups)) {}

    static DefaultGroups all() { return DefaultGroups(Kind::All); }
    static DefaultGroups list(std::vector<GroupName> groups) {
        return DefaultGroups(Kind::List, std::move(groups));
    }
    /// Создать отсортированный дедуплицированный список групп (паритет с upstream).
    static DefaultGroups from_groups(std::vector<GroupName> groups);

    Kind kind() const noexcept { return kind_; }
    bool is_all() const noexcept { return kind_ == Kind::All; }
    bool is_list() const noexcept { return kind_ == Kind::List; }
    const std::vector<GroupName>& groups() const noexcept { return groups_; }

    std::string to_string() const;

    auto operator<=>(const DefaultGroups& other) const = default;
    bool operator==(const DefaultGroups& other) const = default;

private:
    Kind kind_{Kind::List};
    std::vector<GroupName> groups_;
};

// ============================================================================
// PEP 825 wheel variant компоненты (upstream variant.rs)
// ============================================================================

/// Валидированный namespace варианта колеса PEP 825 (`[a-z0-9_]+`).
class VariantNamespace {
public:
    VariantNamespace() = default;
    explicit VariantNamespace(std::string value);

    static VariantNamespace parse(std::string_view value);
    static std::optional<VariantNamespace> try_parse(std::string_view value) noexcept;
    static VariantNamespace from_static(std::string_view value);

    const std::string& as_str() const noexcept { return value_; }
    operator std::string_view() const noexcept { return value_; }

    auto operator<=>(const VariantNamespace& other) const noexcept = default;
    bool operator==(const VariantNamespace& other) const noexcept = default;

    struct Hash {
        std::size_t operator()(const VariantNamespace& v) const noexcept {
            return std::hash<std::string>{}(v.value_);
        }
    };

private:
    std::string value_;
};

/// Валидированный feature варианта колеса PEP 825 (`[a-z0-9_]+`).
class VariantFeature {
public:
    VariantFeature() = default;
    explicit VariantFeature(std::string value);

    static VariantFeature parse(std::string_view value);
    static std::optional<VariantFeature> try_parse(std::string_view value) noexcept;
    static VariantFeature from_static(std::string_view value);

    const std::string& as_str() const noexcept { return value_; }
    operator std::string_view() const noexcept { return value_; }

    auto operator<=>(const VariantFeature& other) const noexcept = default;
    bool operator==(const VariantFeature& other) const noexcept = default;

    struct Hash {
        std::size_t operator()(const VariantFeature& v) const noexcept {
            return std::hash<std::string>{}(v.value_);
        }
    };

private:
    std::string value_;
};

/// Валидированное значение свойства варианта колеса PEP 825 (`[a-z0-9_.]+`).
class VariantValue {
public:
    VariantValue() = default;
    explicit VariantValue(std::string value);

    static VariantValue parse(std::string_view value);
    static std::optional<VariantValue> try_parse(std::string_view value) noexcept;
    static VariantValue from_static(std::string_view value);

    const std::string& as_str() const noexcept { return value_; }
    operator std::string_view() const noexcept { return value_; }

    auto operator<=>(const VariantValue& other) const noexcept = default;
    bool operator==(const VariantValue& other) const noexcept = default;

    struct Hash {
        std::size_t operator()(const VariantValue& v) const noexcept {
            return std::hash<std::string>{}(v.value_);
        }
    };

private:
    std::string value_;
};

} // namespace yv

namespace std {

template <>
struct hash<yv::PackageName> {
    std::size_t operator()(const yv::PackageName& n) const noexcept {
        return yv::PackageName::Hash{}(n);
    }
};

template <>
struct hash<yv::ExtraName> {
    std::size_t operator()(const yv::ExtraName& n) const noexcept {
        return yv::ExtraName::Hash{}(n);
    }
};

template <>
struct hash<yv::GroupName> {
    std::size_t operator()(const yv::GroupName& n) const noexcept {
        return yv::GroupName::Hash{}(n);
    }
};

template <>
struct hash<yv::VariantNamespace> {
    std::size_t operator()(const yv::VariantNamespace& v) const noexcept {
        return yv::VariantNamespace::Hash{}(v);
    }
};

template <>
struct hash<yv::VariantFeature> {
    std::size_t operator()(const yv::VariantFeature& v) const noexcept {
        return yv::VariantFeature::Hash{}(v);
    }
};

template <>
struct hash<yv::VariantValue> {
    std::size_t operator()(const yv::VariantValue& v) const noexcept {
        return yv::VariantValue::Hash{}(v);
    }
};

} // namespace std
