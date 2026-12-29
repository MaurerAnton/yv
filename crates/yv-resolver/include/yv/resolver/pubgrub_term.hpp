#pragma once
// Термы PubGrub (Positive/Negative VersionRanges) и отношения множеств

#include "yv/pep440.hpp"

#include <compare>
#include <cstdint>
#include <string>

namespace yv::resolver {

/// Отношение между двумя множествами версий или термом и частичным решением
enum class SetRelation : std::uint8_t {
    Satisfied,    // this ⊆ other
    Contradicted, // this ∩ other = ∅
    Inconclusive, // частичное пересечение
};

/// Терм PubGrub: ограничение на версии пакета (Positive или Negative)
///
/// Математически представляет подмножество вселенной V ∪ {⊥}, где ⊥ — пакет не выбран:
/// - Positive(r) -> множество r (⊥ ∉ Positive(r): пакет обязан быть выбран)
/// - Negative(r) -> множество (V \ r) ∪ {⊥} (⊥ ∈ Negative(r): пакет не выбран или версия ∉ r)
///   - Negative(∅) = V ∪ {⊥} = Term::any() (ограничений нет)
///   - Negative(V) = {⊥} (пакет запрещён / не выбран, множество НЕ пусто)
struct Term {
    yv::VersionRanges ranges;
    bool positive{false};

    Term() : ranges(yv::VersionRanges::empty()), positive(false) {}

    static Term positive_range(yv::VersionRanges r) {
        Term t;
        t.ranges = std::move(r);
        t.positive = true;
        return t;
    }

    static Term negative_range(yv::VersionRanges r) {
        Term t;
        t.ranges = std::move(r);
        t.positive = false;
        return t;
    }

    static Term any() { return negative_range(yv::VersionRanges::empty()); }
    static Term empty() { return positive_range(yv::VersionRanges::empty()); }

    bool is_positive() const noexcept { return positive; }
    bool is_negative() const noexcept { return !positive; }

    /// Возвращает эквивалентное представление в виде подмножества версий V (без ⊥)
    yv::VersionRanges as_ranges() const {
        return positive ? ranges : ranges.complement();
    }

    /// Проверка пустоты терма в V ∪ {⊥}: Negative(r) всегда содержит ⊥ и никогда не пуст
    bool is_empty() const { return positive && ranges.is_empty(); }

    /// Проверка, содержит ли терм конкретную версию
    bool contains(const yv::Version& v) const {
        return positive ? ranges.contains(v) : !ranges.contains(v);
    }

    /// Логическое отрицание терма
    Term negate() const {
        Term t = *this;
        t.positive = !positive;
        return t;
    }

    /// Пересечение двух термов: this ∩ other
    Term intersection(const Term& other) const;

    /// Объединение двух термов: this ∪ other
    Term union_with(const Term& other) const;

    /// Отношение this к other (this ⊆ other -> Satisfied, this ∩ other = ∅ -> Contradicted)
    SetRelation relation(const Term& other) const;

    std::string to_string() const;

    bool operator==(const Term& other) const {
        return positive == other.positive && ranges == other.ranges;
    }
    bool operator!=(const Term& other) const { return !(*this == other); }
};

} // namespace yv::resolver
