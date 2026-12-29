// Реализация алгебры термов PubGrub (пересечение, объединение, отношение, строковое представление)

#include "yv/resolver/pubgrub_term.hpp"

#include <sstream>

namespace yv::resolver {

Term Term::intersection(const Term& other) const {
    if (positive && other.positive) {
        return positive_range(ranges.intersection(other.ranges));
    }
    if (positive && !other.positive) {
        return positive_range(ranges.intersection(other.ranges.complement()));
    }
    if (!positive && other.positive) {
        return positive_range(other.ranges.intersection(ranges.complement()));
    }
    // Negative(a) ∩ Negative(b) = ~(a ∪ b)
    return negative_range(ranges.union_with(other.ranges));
}

Term Term::union_with(const Term& other) const {
    if (positive && other.positive) {
        return positive_range(ranges.union_with(other.ranges));
    }
    if (positive && !other.positive) {
        // a ∪ ~b = ~(b ∩ ~a)
        return negative_range(other.ranges.intersection(ranges.complement()));
    }
    if (!positive && other.positive) {
        // ~a ∪ b = ~(a ∩ ~b)
        return negative_range(ranges.intersection(other.ranges.complement()));
    }
    // ~a ∪ ~b = ~(a ∩ b)
    return negative_range(ranges.intersection(other.ranges));
}

SetRelation Term::relation(const Term& other) const {
    // Полная 4-случайная алгебра PubGrub в пространстве V ∪ {⊥} (где ⊥ ∈ Negative(r)):
    if (positive && other.positive) {
        if (ranges.is_subset(other.ranges)) return SetRelation::Satisfied;
        if (ranges.is_disjoint(other.ranges)) return SetRelation::Contradicted;
        return SetRelation::Inconclusive;
    }
    if (positive && !other.positive) {
        // Pos(A) ⊆ (V \ B) ∪ {⊥}  <=>  A ∩ B = ∅
        // Pos(A) ∩ ((V \ B) ∪ {⊥}) = ∅  <=>  A ⊆ B
        if (ranges.is_disjoint(other.ranges)) return SetRelation::Satisfied;
        if (ranges.is_subset(other.ranges)) return SetRelation::Contradicted;
        return SetRelation::Inconclusive;
    }
    if (!positive && other.positive) {
        // ⊥ ∈ Neg(A), но ⊥ ∉ Pos(B) => никогда не Satisfied
        // ((V \ A) ∪ {⊥}) ∩ B = ∅  <=>  B ⊆ A
        if (other.ranges.is_subset(ranges)) return SetRelation::Contradicted;
        return SetRelation::Inconclusive;
    }
    // !positive && !other.positive:
    // ⊥ ∈ Neg(A) ∩ Neg(B) => никогда не Contradicted
    // (V \ A) ⊆ (V \ B)  <=>  B ⊆ A
    if (other.ranges.is_subset(ranges)) return SetRelation::Satisfied;
    return SetRelation::Inconclusive;
}

std::string Term::to_string() const {
    if (positive) {
        if (ranges.is_full()) return "*";
        if (ranges.is_empty()) return "<empty>";
        return ranges.to_string();
    }
    if (ranges.is_full()) return "not (*)";
    if (ranges.is_empty()) return "*";
    return "not (" + ranges.to_string() + ")";
}

} // namespace yv::resolver
