#pragma once
// Алгебра диапазонов версий (порт pubgrub::Ranges<Version> и VersionRangesExt из uv-pep440)

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace yv {

class Version;
class VersionSpecifier;
class VersionSpecifiers;

/// Граница интервала версий (аналог std::ops::Bound<Version> в Rust).
enum class BoundKind : uint8_t {
    Unbounded,
    Included,
    Excluded,
};

struct VersionBound {
    BoundKind kind{BoundKind::Unbounded};
    std::optional<Version> version;

    static VersionBound unbounded();
    static VersionBound included(Version v);
    static VersionBound excluded(Version v);

    bool is_unbounded() const { return kind == BoundKind::Unbounded; }
    bool is_included() const { return kind == BoundKind::Included; }
    bool is_excluded() const { return kind == BoundKind::Excluded; }

    bool operator==(const VersionBound& other) const;
    bool operator!=(const VersionBound& other) const { return !(*this == other); }
};

/// Нижняя граница интервала версий (порядок: Unbounded < Included(v) < Excluded(v)).
struct LowerBound {
    VersionBound bound;

    static LowerBound unbounded() { return {VersionBound::unbounded()}; }
    static LowerBound included(Version v);
    static LowerBound excluded(Version v);

    bool operator==(const LowerBound& other) const { return bound == other.bound; }
    std::strong_ordering operator<=>(const LowerBound& other) const;
};

/// Верхняя граница интервала версий (порядок: Excluded(v) < Included(v) < Unbounded).
struct UpperBound {
    VersionBound bound;

    static UpperBound unbounded() { return {VersionBound::unbounded()}; }
    static UpperBound included(Version v);
    static UpperBound excluded(Version v);

    bool operator==(const UpperBound& other) const { return bound == other.bound; }
    std::strong_ordering operator<=>(const UpperBound& other) const;
};

/// Интервал версий [lower, upper] с произвольной открытостью/закрытостью границ.
struct VersionInterval {
    VersionBound lower;
    VersionBound upper;

    bool contains(const Version& v) const;
    bool is_empty() const;
    bool operator==(const VersionInterval& other) const;
    bool operator!=(const VersionInterval& other) const { return !(*this == other); }
};

/// Каноническое объединение непересекающихся отсортированных интервалов PEP 440 версий.
/// Используется напрямую PubGrub-резолвером и спецификаторами версий.
class VersionRanges {
public:
    VersionRanges() = default;

    // --- Базовые конструкторы множеств ---
    static VersionRanges empty();
    static VersionRanges full();
    static VersionRanges singleton(Version v);
    static VersionRanges lower_bounded(Version v);          // >= v
    static VersionRanges strictly_lower_bounded(Version v); // > v
    static VersionRanges upper_bounded(Version v);          // <= v
    static VersionRanges strictly_upper_bounded(Version v); // < v
    static VersionRanges between(Version low, Version high); // [low, high)
    static VersionRanges from_range_bounds(VersionBound low, VersionBound high);

    // --- Преобразование из PEP 440 спецификаторов ---
    static VersionRanges from_specifier(const VersionSpecifier& spec);
    static VersionRanges from_specifiers(const VersionSpecifiers& specs);

    // --- Запросы ---
    bool is_empty() const { return segments_.empty(); }
    bool is_full() const;
    bool contains(const Version& v) const;
    size_t segment_count() const { return segments_.size(); }
    const std::vector<VersionInterval>& segments() const { return segments_; }
    const std::vector<VersionInterval>& iter() const { return segments_; }

    /// Возвращает единственную версию, если множество состоит ровно из одной точки [v, v].
    std::optional<Version> only_version() const;

    /// Возвращает внешнюю охватывающую пару границ (если множество не пусто).
    std::optional<VersionInterval> bounding_range() const;

    // --- Теоретико-множественная алгебра ---
    VersionRanges complement() const;
    VersionRanges union_with(const VersionRanges& other) const;
    VersionRanges intersection(const VersionRanges& other) const;
    bool is_disjoint(const VersionRanges& other) const;
    bool is_subset(const VersionRanges& other) const;

    // --- Обратная конвертация и отображение ---
    VersionSpecifiers to_specifiers() const;
    std::string to_string() const;

    bool operator==(const VersionRanges& other) const { return segments_ == other.segments_; }
    bool operator!=(const VersionRanges& other) const { return !(*this == other); }

private:
    explicit VersionRanges(std::vector<VersionInterval> segments);
    void normalize();

    std::vector<VersionInterval> segments_;
};

/// Команда повышения версии (для `yv version --bump`).
enum class BumpCommand : uint8_t {
    Major,
    Minor,
    Patch,
    Stable,
    Alpha,
    Beta,
    Rc,
    Post,
    Dev,
};

/// Повышает версию PEP 440 согласно команде bump (паритет с uv-pep440 / uv version).
Version bump_version(const Version& v, BumpCommand cmd);

} // namespace yv
