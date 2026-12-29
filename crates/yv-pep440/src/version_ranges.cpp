#include "yv/pep440.hpp"

#include <algorithm>
#include <limits>
#include <sstream>

namespace yv {

// ============================================================
// VersionBound / LowerBound / UpperBound / VersionInterval
// ============================================================

VersionBound VersionBound::unbounded() { return VersionBound{BoundKind::Unbounded, std::nullopt}; }
VersionBound VersionBound::included(Version v) { return VersionBound{BoundKind::Included, std::move(v)}; }
VersionBound VersionBound::excluded(Version v) { return VersionBound{BoundKind::Excluded, std::move(v)}; }

bool VersionBound::operator==(const VersionBound& other) const {
    if (kind != other.kind) return false;
    if (kind == BoundKind::Unbounded) return true;
    return version == other.version;
}

LowerBound LowerBound::included(Version v) { return {VersionBound::included(std::move(v))}; }
LowerBound LowerBound::excluded(Version v) { return {VersionBound::excluded(std::move(v))}; }

std::strong_ordering LowerBound::operator<=>(const LowerBound& other) const {
    if (bound.is_unbounded() && other.bound.is_unbounded()) return std::strong_ordering::equal;
    if (bound.is_unbounded()) return std::strong_ordering::less;
    if (other.bound.is_unbounded()) return std::strong_ordering::greater;
    if (auto cmp = *bound.version <=> *other.bound.version; cmp != std::strong_ordering::equal) return cmp;
    // Для нижней границы: Included(v) < Excluded(v)
    if (bound.kind == other.bound.kind) return std::strong_ordering::equal;
    return bound.is_included() ? std::strong_ordering::less : std::strong_ordering::greater;
}

UpperBound UpperBound::included(Version v) { return {VersionBound::included(std::move(v))}; }
UpperBound UpperBound::excluded(Version v) { return {VersionBound::excluded(std::move(v))}; }

std::strong_ordering UpperBound::operator<=>(const UpperBound& other) const {
    if (bound.is_unbounded() && other.bound.is_unbounded()) return std::strong_ordering::equal;
    if (bound.is_unbounded()) return std::strong_ordering::greater;
    if (other.bound.is_unbounded()) return std::strong_ordering::less;
    if (auto cmp = *bound.version <=> *other.bound.version; cmp != std::strong_ordering::equal) return cmp;
    // Для верхней границы: Excluded(v) < Included(v)
    if (bound.kind == other.bound.kind) return std::strong_ordering::equal;
    return bound.is_excluded() ? std::strong_ordering::less : std::strong_ordering::greater;
}

bool VersionInterval::contains(const Version& v) const {
    if (lower.is_included() && v < *lower.version) return false;
    if (lower.is_excluded() && v <= *lower.version) return false;
    if (upper.is_included() && v > *upper.version) return false;
    if (upper.is_excluded() && v >= *upper.version) return false;
    return true;
}

bool VersionInterval::is_empty() const {
    if (lower.is_unbounded() || upper.is_unbounded()) return false;
    auto cmp = *lower.version <=> *upper.version;
    if (cmp == std::strong_ordering::greater) return true;
    if (cmp == std::strong_ordering::equal) {
        return !(lower.is_included() && upper.is_included());
    }
    return false;
}

bool VersionInterval::operator==(const VersionInterval& other) const {
    return lower == other.lower && upper == other.upper;
}

namespace {

/// Проверяет, пересекаются или соприкасаются ли два отсортированных интервала a и b (a.lower <= b.lower).
bool intervals_overlap_or_touch(const VersionInterval& a, const VersionInterval& b) {
    if (a.upper.is_unbounded()) return true;
    if (b.lower.is_unbounded()) return true;
    auto cmp = *a.upper.version <=> *b.lower.version;
    if (cmp == std::strong_ordering::greater) return true;
    if (cmp == std::strong_ordering::less) return false;
    // Одинаковая точка границы: соприкасаются, если хотя бы одна из сторон включена
    return a.upper.is_included() || b.lower.is_included();
}

/// Строит версию с максимальной локальной частью (для закрытия ==V и <=V).
Version with_local_max(const Version& v) {
    Version out = v;
    out.with_local(LocalVersion::max_version());
    return out;
}

/// Строит версию, ограничивающую post-релизы и локальную часть (для >V по PEP 440).
Version with_post_and_local_max(const Version& v) {
    Version out = v;
    out.with_post(std::numeric_limits<uint64_t>::max());
    out.with_dev(std::nullopt);
    out.with_local(LocalVersion::max_version());
    return out;
}

} // namespace

// ============================================================
// VersionRanges
// ============================================================

VersionRanges::VersionRanges(std::vector<VersionInterval> segments)
    : segments_(std::move(segments)) {
    normalize();
}

void VersionRanges::normalize() {
    // Удаляем пустые интервалы
    std::erase_if(segments_, [](const VersionInterval& seg) { return seg.is_empty(); });
    if (segments_.size() <= 1) return;

    // Сортируем по нижней границе, затем по верхней
    std::sort(segments_.begin(), segments_.end(), [](const VersionInterval& a, const VersionInterval& b) {
        if (auto cmp = LowerBound{a.lower} <=> LowerBound{b.lower}; cmp != std::strong_ordering::equal) {
            return cmp == std::strong_ordering::less;
        }
        return (UpperBound{a.upper} <=> UpperBound{b.upper}) == std::strong_ordering::less;
    });

    // Сливаем пересекающиеся и смежные интервалы
    std::vector<VersionInterval> merged;
    merged.reserve(segments_.size());
    merged.push_back(std::move(segments_[0]));
    for (size_t i = 1; i < segments_.size(); ++i) {
        auto& back = merged.back();
        const auto& cur = segments_[i];
        if (intervals_overlap_or_touch(back, cur)) {
            if ((UpperBound{cur.upper} <=> UpperBound{back.upper}) == std::strong_ordering::greater) {
                back.upper = cur.upper;
            }
        } else {
            merged.push_back(cur);
        }
    }
    segments_ = std::move(merged);
}

VersionRanges VersionRanges::empty() { return VersionRanges{}; }

VersionRanges VersionRanges::full() {
    return VersionRanges({VersionInterval{VersionBound::unbounded(), VersionBound::unbounded()}});
}

VersionRanges VersionRanges::singleton(Version v) {
    return VersionRanges({VersionInterval{VersionBound::included(v), VersionBound::included(std::move(v))}});
}

VersionRanges VersionRanges::lower_bounded(Version v) {
    return VersionRanges({VersionInterval{VersionBound::included(std::move(v)), VersionBound::unbounded()}});
}

VersionRanges VersionRanges::strictly_lower_bounded(Version v) {
    return VersionRanges({VersionInterval{VersionBound::excluded(std::move(v)), VersionBound::unbounded()}});
}

VersionRanges VersionRanges::upper_bounded(Version v) {
    return VersionRanges({VersionInterval{VersionBound::unbounded(), VersionBound::included(std::move(v))}});
}

VersionRanges VersionRanges::strictly_upper_bounded(Version v) {
    return VersionRanges({VersionInterval{VersionBound::unbounded(), VersionBound::excluded(std::move(v))}});
}

VersionRanges VersionRanges::between(Version low, Version high) {
    return from_range_bounds(VersionBound::included(std::move(low)),
                             VersionBound::excluded(std::move(high)));
}

VersionRanges VersionRanges::from_range_bounds(VersionBound low, VersionBound high) {
    return VersionRanges({VersionInterval{std::move(low), std::move(high)}});
}

VersionRanges VersionRanges::from_specifier(const VersionSpecifier& spec) {
    using enum Operator;
    const Version& v = spec.get_version();
    switch (spec.get_operator()) {
        case Equal:
            if (v.is_local()) return singleton(v);
            return from_range_bounds(VersionBound::included(v),
                                     VersionBound::included(with_local_max(v)));
        case NotEqual:
            return from_specifier(VersionSpecifier::equals_version(v)).complement();
        case ExactEqual:
            return singleton(v);
        case EqualStar: {
            auto low = Version::min_sentinel(v.epoch(), v.release());
            auto next_rel = v.release();
            if (!next_rel.empty() && next_rel.back() < std::numeric_limits<uint64_t>::max()) {
                next_rel.back() += 1;
                auto high = Version::min_sentinel(v.epoch(), std::move(next_rel));
                return from_range_bounds(VersionBound::included(std::move(low)),
                                         VersionBound::excluded(std::move(high)));
            }
            return from_range_bounds(VersionBound::included(std::move(low)),
                                     VersionBound::included(Version::max_sentinel(v.epoch(), v.release())));
        }
        case NotEqualStar:
            return from_specifier(VersionSpecifier::equals_star_version(v)).complement();
        case TildeEqual: {
            auto low = from_specifier(VersionSpecifier::greater_than_equal_version(v));
            auto prefix = v.release();
            if (prefix.size() >= 2) prefix.pop_back();
            Version prefix_ver(std::move(prefix));
            prefix_ver.with_epoch(v.epoch());
            auto high = from_specifier(VersionSpecifier::equals_star_version(std::move(prefix_ver)));
            return low.intersection(high);
        }
        case LessThan: {
            if (!v.any_prerelease() && !v.is_post()) {
                return strictly_upper_bounded(Version::min_sentinel(v.epoch(), v.release()));
            }
            if (v.is_pre() && !v.is_dev() && !v.is_post()) {
                Version dev0 = v.without_local_copy();
                dev0.with_dev(0);
                return strictly_upper_bounded(std::move(dev0));
            }
            return strictly_upper_bounded(v.without_local_copy());
        }
        case LessThanEqual:
            return upper_bounded(with_local_max(v));
        case GreaterThan: {
            if (!v.is_post() && !v.is_dev()) {
                return strictly_lower_bounded(with_post_and_local_max(v));
            }
            return strictly_lower_bounded(with_local_max(v));
        }
        case GreaterThanEqual:
            return lower_bounded(v.without_local_copy());
    }
    return full();
}

VersionRanges VersionRanges::from_specifiers(const VersionSpecifiers& specs) {
    VersionRanges acc = full();
    for (const auto& s : specs) {
        acc = acc.intersection(from_specifier(s));
        if (acc.is_empty()) break;
    }
    return acc;
}

bool VersionRanges::is_full() const {
    return segments_.size() == 1 &&
           segments_[0].lower.is_unbounded() &&
           segments_[0].upper.is_unbounded();
}

bool VersionRanges::contains(const Version& v) const {
    for (const auto& seg : segments_) {
        if (seg.contains(v)) return true;
    }
    return false;
}

std::optional<Version> VersionRanges::only_version() const {
    if (segments_.size() != 1) return std::nullopt;
    const auto& seg = segments_[0];
    if (seg.lower.is_included() && seg.upper.is_included() && *seg.lower.version == *seg.upper.version) {
        return *seg.lower.version;
    }
    return std::nullopt;
}

std::optional<VersionInterval> VersionRanges::bounding_range() const {
    if (segments_.empty()) return std::nullopt;
    return VersionInterval{segments_.front().lower, segments_.back().upper};
}

VersionRanges VersionRanges::complement() const {
    if (segments_.empty()) return full();
    std::vector<VersionInterval> out;
    VersionBound cur_low = VersionBound::unbounded();

    for (const auto& seg : segments_) {
        if (!seg.lower.is_unbounded()) {
            VersionBound gap_high = seg.lower.is_included()
                ? VersionBound::excluded(*seg.lower.version)
                : VersionBound::included(*seg.lower.version);
            out.push_back(VersionInterval{cur_low, std::move(gap_high)});
        }
        if (seg.upper.is_unbounded()) {
            return VersionRanges(std::move(out));
        }
        cur_low = seg.upper.is_included()
            ? VersionBound::excluded(*seg.upper.version)
            : VersionBound::included(*seg.upper.version);
    }
    out.push_back(VersionInterval{std::move(cur_low), VersionBound::unbounded()});
    return VersionRanges(std::move(out));
}

VersionRanges VersionRanges::union_with(const VersionRanges& other) const {
    std::vector<VersionInterval> all;
    all.reserve(segments_.size() + other.segments_.size());
    all.insert(all.end(), segments_.begin(), segments_.end());
    all.insert(all.end(), other.segments_.begin(), other.segments_.end());
    return VersionRanges(std::move(all));
}

VersionRanges VersionRanges::intersection(const VersionRanges& other) const {
    if (segments_.empty() || other.segments_.empty()) return empty();
    std::vector<VersionInterval> out;
    size_t i = 0, j = 0;
    while (i < segments_.size() && j < other.segments_.size()) {
        const auto& a = segments_[i];
        const auto& b = other.segments_[j];

        VersionBound low = ((LowerBound{a.lower} <=> LowerBound{b.lower}) == std::strong_ordering::greater)
            ? a.lower : b.lower;
        VersionBound high = ((UpperBound{a.upper} <=> UpperBound{b.upper}) == std::strong_ordering::less)
            ? a.upper : b.upper;

        VersionInterval cand{std::move(low), std::move(high)};
        if (!cand.is_empty()) out.push_back(std::move(cand));

        if ((UpperBound{a.upper} <=> UpperBound{b.upper}) == std::strong_ordering::less) {
            ++i;
        } else {
            ++j;
        }
    }
    return VersionRanges(std::move(out));
}

bool VersionRanges::is_disjoint(const VersionRanges& other) const {
    return intersection(other).is_empty();
}

bool VersionRanges::is_subset(const VersionRanges& other) const {
    return intersection(other.complement()).is_empty();
}

VersionSpecifiers VersionRanges::to_specifiers() const {
    std::vector<VersionSpecifier> out;
    if (segments_.empty() || is_full()) return VersionSpecifiers(std::move(out));
    if (segments_.size() == 1) {
        const auto& seg = segments_[0];
        if (seg.lower.is_included() && seg.upper.is_included() &&
            seg.lower.version->without_local_copy() == seg.upper.version->without_local_copy()) {
            out.push_back(VersionSpecifier::equals_version(seg.lower.version->without_local_copy()));
            return VersionSpecifiers(std::move(out));
        }
        if (seg.lower.is_included()) {
            out.push_back(VersionSpecifier::greater_than_equal_version(seg.lower.version->without_local_copy()));
        } else if (seg.lower.is_excluded()) {
            out.push_back(VersionSpecifier::greater_than_version(seg.lower.version->without_local_copy()));
        }
        if (seg.upper.is_included()) {
            out.push_back(VersionSpecifier::less_than_equal_version(seg.upper.version->without_local_copy()));
        } else if (seg.upper.is_excluded()) {
            out.push_back(VersionSpecifier::less_than_version(seg.upper.version->without_local_copy()));
        }
    } else {
        auto br = bounding_range();
        if (br) {
            if (br->lower.is_included())
                out.push_back(VersionSpecifier::greater_than_equal_version(br->lower.version->without_local_copy()));
            else if (br->lower.is_excluded())
                out.push_back(VersionSpecifier::greater_than_version(br->lower.version->without_local_copy()));
            if (br->upper.is_included())
                out.push_back(VersionSpecifier::less_than_equal_version(br->upper.version->without_local_copy()));
            else if (br->upper.is_excluded())
                out.push_back(VersionSpecifier::less_than_version(br->upper.version->without_local_copy()));
        }
    }
    return VersionSpecifiers(std::move(out));
}

std::string VersionRanges::to_string() const {
    if (segments_.empty()) return "∅";
    if (is_full()) return "*";
    std::ostringstream oss;
    for (size_t i = 0; i < segments_.size(); ++i) {
        if (i > 0) oss << " OR ";
        const auto& seg = segments_[i];
        if (seg.lower.is_included() && seg.upper.is_included() &&
            *seg.lower.version == *seg.upper.version) {
            oss << "==" << seg.lower.version->to_string();
            continue;
        }
        bool need_comma = false;
        if (seg.lower.is_included()) {
            oss << ">=" << seg.lower.version->to_string();
            need_comma = true;
        } else if (seg.lower.is_excluded()) {
            oss << ">" << seg.lower.version->to_string();
            need_comma = true;
        }
        if (seg.upper.is_included()) {
            if (need_comma) oss << ", ";
            oss << "<=" << seg.upper.version->to_string();
        } else if (seg.upper.is_excluded()) {
            if (need_comma) oss << ", ";
            oss << "<" << seg.upper.version->to_string();
        }
    }
    return oss.str();
}

// ============================================================
// bump_version (повышение версии для `yv version --bump`)
// ============================================================

Version bump_version(const Version& v, BumpCommand cmd) {
    auto rel = v.release_numbers();
    if (rel.empty()) rel = {0};

    auto ensure_len = [&](size_t n) {
        while (rel.size() < n) rel.push_back(0);
    };

    Version out;
    out.with_epoch(v.epoch());

    switch (cmd) {
        case BumpCommand::Major:
            rel[0] += 1;
            for (size_t i = 1; i < rel.size(); ++i) rel[i] = 0;
            return out.with_release(std::move(rel));
        case BumpCommand::Minor:
            ensure_len(2);
            rel[1] += 1;
            for (size_t i = 2; i < rel.size(); ++i) rel[i] = 0;
            return out.with_release(std::move(rel));
        case BumpCommand::Patch:
            ensure_len(3);
            rel[2] += 1;
            for (size_t i = 3; i < rel.size(); ++i) rel[i] = 0;
            return out.with_release(std::move(rel));
        case BumpCommand::Stable:
            return out.with_release(std::move(rel));
        case BumpCommand::Alpha: {
            out = out.with_release(std::move(rel));
            uint64_t n = (v.pre() && v.pre()->kind == PrereleaseKind::Alpha) ? (v.pre()->number + 1) : 1;
            out.with_pre(Prerelease{PrereleaseKind::Alpha, n});
            return out;
        }
        case BumpCommand::Beta: {
            out = out.with_release(std::move(rel));
            uint64_t n = (v.pre() && v.pre()->kind == PrereleaseKind::Beta) ? (v.pre()->number + 1) : 1;
            out.with_pre(Prerelease{PrereleaseKind::Beta, n});
            return out;
        }
        case BumpCommand::Rc: {
            out = out.with_release(std::move(rel));
            uint64_t n = (v.pre() && v.pre()->kind == PrereleaseKind::Rc) ? (v.pre()->number + 1) : 1;
            out.with_pre(Prerelease{PrereleaseKind::Rc, n});
            return out;
        }
        case BumpCommand::Post: {
            out = v.without_local_copy();
            out.with_dev(std::nullopt);
            out.with_post(v.post() ? (*v.post() + 1) : 1);
            return out;
        }
        case BumpCommand::Dev: {
            out = v.without_local_copy();
            out.with_dev(v.dev() ? (*v.dev() + 1) : 1);
            return out;
        }
    }
    return v;
}

} // namespace yv
