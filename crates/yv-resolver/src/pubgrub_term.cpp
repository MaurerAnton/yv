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
    const yv::VersionRanges self_set = as_ranges();
    const yv::VersionRanges other_set = other.as_ranges();

    if (self_set.is_subset(other_set)) {
        return SetRelation::Satisfied;
    }
    if (self_set.is_disjoint(other_set)) {
        return SetRelation::Contradicted;
    }
    return SetRelation::Inconclusive;
}

std::string Term::to_string() const {
    if (positive) {
        if (ranges.is_full()) return "*";
        if (ranges.is_empty()) return "<empty>";
        return ranges.to_string();
    }
    if (ranges.is_full()) return "<empty>";
    if (ranges.is_empty()) return "*";
    return "not (" + ranges.to_string() + ")";
}

} // namespace yv::resolver
