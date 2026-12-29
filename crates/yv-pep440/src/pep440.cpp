#include "yv/pep440.hpp"

#include <algorithm>
#include <cctype>
#include <limits>
#include <sstream>

namespace yv {

namespace {

/// Проверка равенства строк без учёта регистра ASCII.
bool iequals_ascii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        auto ca = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(a[i])));
        auto cb = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(b[i])));
        if (ca != cb) return false;
    }
    return true;
}

/// Убирает пробельные символы ASCII по краям.
std::string_view trim_ascii(std::string_view sv) {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())))
        sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())))
        sv.remove_suffix(1);
    return sv;
}

/// Смешивание 64-битного хэша (FNV-1a / splitmix64) для стабильного хэширования версий.
inline void hash_mix(uint64_t& h, uint64_t x) noexcept {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    x ^= (x >> 31);
    h ^= x + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
}

/// Возвращает стадию PEP 440 внутри одного сегмента (epoch, release):
/// -1 = min_sentinel, 0 = pure dev, 1 = pre, 2 = final, 3 = post, 4 = max_sentinel.
int version_stage(bool is_min, bool is_max,
                  const std::optional<Prerelease>& pre,
                  const std::optional<uint64_t>& post,
                  const std::optional<uint64_t>& dev) noexcept {
    if (is_min) return -1;
    if (is_max) return 4;
    if (!pre.has_value() && !post.has_value() && dev.has_value()) return 0;
    if (pre.has_value()) return 1;
    if (!post.has_value()) return 2;
    return 3;
}

/// Сравнение опционального dev-номера по PEP 440: наличие dev меньше отсутствия dev.
std::strong_ordering compare_dev(const std::optional<uint64_t>& a,
                                 const std::optional<uint64_t>& b) noexcept {
    if (a.has_value() != b.has_value()) {
        return a.has_value() ? std::strong_ordering::less : std::strong_ordering::greater;
    }
    if (a.has_value()) return *a <=> *b;
    return std::strong_ordering::equal;
}

/// Сравнение опционального post-номера по PEP 440: отсутствие post меньше наличия post.
std::strong_ordering compare_post(const std::optional<uint64_t>& a,
                                  const std::optional<uint64_t>& b) noexcept {
    if (a.has_value() != b.has_value()) {
        return a.has_value() ? std::strong_ordering::greater : std::strong_ordering::less;
    }
    if (a.has_value()) return *a <=> *b;
    return std::strong_ordering::equal;
}

} // namespace

// ============================================================
// Version
// ============================================================

Version::Version() : release_{0} {}

Version::Version(std::vector<uint64_t> release)
    : release_(release.empty() ? std::vector<uint64_t>{0} : std::move(release)) {}

Version Version::parse(std::string_view s) {
    detail::VersionParser parser(s);
    Version v = parser.parse();
    v.raw_string_ = std::string(trim_ascii(s));
    return v;
}

std::optional<Version> Version::try_parse(std::string_view s) {
    try {
        return parse(s);
    } catch (const VersionParseError&) {
        return std::nullopt;
    }
}

Version Version::from_str_with_lenient(std::string_view s) {
    auto trimmed = trim_ascii(s);
    if (auto exact = try_parse(trimmed)) return *exact;
    // Мягкий разбор устаревших строк: заменяем подчёркивания/дефисы, пробуем выделить числовую основу
    std::string cleaned;
    cleaned.reserve(trimmed.size());
    for (char c : trimmed) {
        if (c == '_') cleaned.push_back('.');
        else cleaned.push_back(c);
    }
    if (auto v = try_parse(cleaned)) return *v;
    throw VersionParseError("Invalid PEP 440 version: " + std::string(s));
}

Version Version::min_version() {
    Version v({0});
    v.dev_ = 0;
    return v;
}

Version Version::max_version() {
    return max_sentinel(std::numeric_limits<uint64_t>::max(),
                        {std::numeric_limits<uint64_t>::max()});
}

Version Version::min_sentinel(uint64_t epoch, std::vector<uint64_t> release) {
    Version v(std::move(release));
    v.epoch_ = epoch;
    v.is_min_sentinel_ = true;
    return v;
}

Version Version::max_sentinel(uint64_t epoch, std::vector<uint64_t> release) {
    Version v(std::move(release));
    v.epoch_ = epoch;
    v.is_max_sentinel_ = true;
    v.local_ = LocalVersion::max_version();
    return v;
}

Version& Version::with_epoch(uint64_t e) { epoch_ = e; raw_string_.clear(); return *this; }
Version& Version::with_pre(std::optional<Prerelease> p) { pre_ = p; raw_string_.clear(); return *this; }
Version& Version::with_post(std::optional<uint64_t> p) { post_ = p; raw_string_.clear(); return *this; }
Version& Version::with_dev(std::optional<uint64_t> d) { dev_ = d; raw_string_.clear(); return *this; }
Version& Version::with_local(LocalVersion lv) { local_ = std::move(lv); raw_string_.clear(); return *this; }
Version& Version::without_local() { local_ = LocalVersion::empty(); raw_string_.clear(); return *this; }

Version Version::with_release(std::vector<uint64_t> release) const {
    Version v = *this;
    v.release_ = release.empty() ? std::vector<uint64_t>{0} : std::move(release);
    v.raw_string_.clear();
    return v;
}

Version Version::without_local_copy() const {
    Version v = *this;
    v.local_ = LocalVersion::empty();
    v.raw_string_.clear();
    return v;
}

uint64_t Version::epoch() const { return epoch_; }
std::vector<uint64_t> Version::release_numbers() const { return release_; }
size_t Version::release_len() const { return release_.size(); }
std::optional<Prerelease> Version::pre() const { return pre_; }
std::optional<uint64_t> Version::post() const { return post_; }
std::optional<uint64_t> Version::dev() const { return dev_; }
const LocalVersion& Version::local() const { return local_; }

Version Version::only_release() const {
    Version v;
    v.epoch_ = epoch_;
    v.release_ = release_;
    return v;
}

Version Version::only_release_trimmed() const {
    auto r = release_;
    while (r.size() > 1 && r.back() == 0) r.pop_back();
    if (r.empty()) r.push_back(0);
    Version v;
    v.epoch_ = epoch_;
    v.release_ = std::move(r);
    return v;
}

Version Version::without_trailing_zeros() const {
    auto r = release_;
    while (r.size() > 1 && r.back() == 0) r.pop_back();
    if (r.empty()) r.push_back(0);
    Version v = *this;
    v.release_ = std::move(r);
    v.raw_string_.clear();
    return v;
}

std::strong_ordering Version::operator<=>(const Version& other) const {
    // 1. Эпоха
    if (auto cmp = epoch_ <=> other.epoch_; cmp != std::strong_ordering::equal) return cmp;

    // 2. Сегменты релиза с дополнением нулями (1.0 == 1.0.0)
    if (auto cmp = compare_release(release_, other.release_); cmp != std::strong_ordering::equal) return cmp;

    // 3. Стадия внутри релиза по PEP 440:
    // min_sentinel < pure dev < pre < final < post < max_sentinel
    const int s1 = version_stage(is_min_sentinel_, is_max_sentinel_, pre_, post_, dev_);
    const int s2 = version_stage(other.is_min_sentinel_, other.is_max_sentinel_,
                                 other.pre_, other.post_, other.dev_);
    if (auto cmp = s1 <=> s2; cmp != std::strong_ordering::equal) return cmp;

    switch (s1) {
        case -1:
        case 4:
            return std::strong_ordering::equal;
        case 0: // Чистый dev-релиз: 1.0.dev0 < 1.0.dev1
            if (auto cmp = *dev_ <=> *other.dev_; cmp != std::strong_ordering::equal) return cmp;
            break;
        case 1: // Pre-релиз: a < b < rc, затем post (none < some), затем dev (some < none)
            if (auto cmp = pre_->kind <=> other.pre_->kind; cmp != std::strong_ordering::equal) return cmp;
            if (auto cmp = pre_->number <=> other.pre_->number; cmp != std::strong_ordering::equal) return cmp;
            if (auto cmp = compare_post(post_, other.post_); cmp != std::strong_ordering::equal) return cmp;
            if (auto cmp = compare_dev(dev_, other.dev_); cmp != std::strong_ordering::equal) return cmp;
            break;
        case 2: // Финальный релиз
            break;
        case 3: // Post-релиз: post0 < post1, затем dev (some < none)
            if (auto cmp = *post_ <=> *other.post_; cmp != std::strong_ordering::equal) return cmp;
            if (auto cmp = compare_dev(dev_, other.dev_); cmp != std::strong_ordering::equal) return cmp;
            break;
    }

    // 4. Локальная часть версии
    return local_ <=> other.local_;
}

bool Version::operator==(const Version& other) const {
    return (*this <=> other) == std::strong_ordering::equal;
}

uint64_t Version::cache_key_hash() const {
    uint64_t h = 0xcbf29ce484222325ULL;
    hash_mix(h, epoch_);
    // Обрезаем хвостовые нули, чтобы равные версии (1.0 и 1.0.0) имели одинаковый хэш
    size_t len = release_.size();
    while (len > 1 && release_[len - 1] == 0) --len;
    hash_mix(h, static_cast<uint64_t>(len));
    for (size_t i = 0; i < len; ++i) hash_mix(h, release_[i]);
    hash_mix(h, static_cast<uint64_t>(is_min_sentinel_ ? 1 : (is_max_sentinel_ ? 2 : 0)));
    if (pre_) {
        hash_mix(h, static_cast<uint64_t>(pre_->kind) + 1);
        hash_mix(h, pre_->number);
    } else {
        hash_mix(h, 0);
    }
    hash_mix(h, post_.has_value() ? (*post_ + 1) : 0);
    hash_mix(h, dev_.has_value() ? (*dev_ + 1) : 0);
    hash_mix(h, static_cast<uint64_t>(local_.kind));
    for (const auto& seg : local_.segments) {
        if (seg.is_number()) {
            hash_mix(h, 1);
            hash_mix(h, seg.as_number());
        } else {
            hash_mix(h, 2);
            hash_mix(h, std::hash<std::string>{}(seg.as_string()));
        }
    }
    return h;
}

std::string Version::to_string() const {
    return to_pep440_string();
}

std::string Version::to_pep440_string() const {
    std::ostringstream oss;
    if (epoch_ > 0) oss << epoch_ << '!';
    for (size_t i = 0; i < release_.size(); ++i) {
        if (i > 0) oss << '.';
        oss << release_[i];
    }
    if (pre_) {
        oss << prerelease_kind_str(pre_->kind) << pre_->number;
    }
    if (post_) oss << ".post" << *post_;
    if (dev_) oss << ".dev" << *dev_;
    if (!local_.is_empty() && !local_.is_max()) {
        oss << '+';
        for (size_t i = 0; i < local_.segments.size(); ++i) {
            if (i > 0) oss << '.';
            const auto& seg = local_.segments[i];
            if (seg.is_number()) oss << seg.as_number();
            else oss << seg.as_string();
        }
    }
    return oss.str();
}

std::string Version::to_short_string() const {
    return to_pep440_string();
}

std::string local_version_to_string(const LocalVersion& lv) {
    std::ostringstream oss;
    for (size_t i = 0; i < lv.segments.size(); ++i) {
        if (i > 0) oss << '.';
        const auto& seg = lv.segments[i];
        if (seg.is_number()) oss << seg.as_number();
        else oss << seg.as_string();
    }
    return oss.str();
}

// ============================================================
// VersionSpecifier
// ============================================================

VersionSpecifier::VersionSpecifier(Operator op, Version ver)
    : operator_(op), version_(std::move(ver)) {}

VersionSpecifier VersionSpecifier::parse(std::string_view s) {
    auto trimmed = trim_ascii(s);
    if (trimmed.empty()) throw VersionSpecifierParseError("Empty version specifier");

    std::string_view op_str;
    std::string_view ver_str;

    if (trimmed.size() >= 3 && trimmed.substr(0, 3) == "===") {
        op_str = "===";
        ver_str = trimmed.substr(3);
    } else if (trimmed.size() >= 2) {
        auto two = trimmed.substr(0, 2);
        if (two == "==" || two == "!=" || two == "<=" || two == ">=" || two == "~=") {
            op_str = two;
            ver_str = trimmed.substr(2);
        }
    }
    if (op_str.empty()) {
        auto one = trimmed.substr(0, 1);
        if (one == "<" || one == ">") {
            op_str = one;
            ver_str = trimmed.substr(1);
        } else {
            op_str = "==";
            ver_str = trimmed;
        }
    }

    auto parsed_op = parse_operator(op_str);
    if (!parsed_op) throw VersionSpecifierParseError("Unknown operator: " + std::string(op_str));
    Operator op = *parsed_op;

    ver_str = trim_ascii(ver_str);
    if (ver_str.empty()) throw VersionSpecifierParseError("Empty version in specifier");

    if (op == Operator::ExactEqual) {
        // Для === сохраняем точную исходную строку, но также пытаемся распарсить Version
        VersionSpecifier spec;
        spec.operator_ = op;
        spec.raw_arbitrary_ = std::string(ver_str);
        if (auto parsed = Version::try_parse(ver_str)) {
            spec.version_ = *parsed;
        }
        return spec;
    }

    bool wildcard = false;
    if (ver_str.ends_with(".*")) {
        wildcard = true;
        ver_str.remove_suffix(2);
    } else if (ver_str.back() == '*') {
        wildcard = true;
        ver_str.remove_suffix(1);
        if (!ver_str.empty() && ver_str.back() == '.') ver_str.remove_suffix(1);
    }

    if (wildcard) {
        auto star_op = operator_to_star(op);
        if (!star_op) {
            throw VersionSpecifierBuildError("Wildcard is only allowed with == and !=");
        }
        op = *star_op;
    }

    if (ver_str.empty()) throw VersionSpecifierParseError("Empty version in specifier");
    Version ver = Version::parse(ver_str);
    if (op == Operator::TildeEqual && ver.release_len() < 2) {
        throw VersionSpecifierBuildError("Compatible release (~=) requires at least two release segments");
    }
    if (!operator_is_local_compatible(op) && ver.is_local()) {
        throw VersionSpecifierBuildError("Local version is not allowed with operator " + std::string(operator_str(op)));
    }
    return VersionSpecifier{op, std::move(ver)};
}

std::optional<VersionSpecifier> VersionSpecifier::from_pattern(Operator op, const VersionPattern& pattern) {
    if (pattern.is_wildcard()) {
        auto star_op = operator_to_star(op);
        if (!star_op) return std::nullopt;
        return VersionSpecifier{*star_op, pattern.get_version()};
    }
    return VersionSpecifier{op, pattern.get_version()};
}

VersionSpecifier VersionSpecifier::equals_version(Version v) { return {Operator::Equal, std::move(v)}; }
VersionSpecifier VersionSpecifier::equals_star_version(Version v) { return {Operator::EqualStar, std::move(v)}; }
VersionSpecifier VersionSpecifier::not_equals_version(Version v) { return {Operator::NotEqual, std::move(v)}; }
VersionSpecifier VersionSpecifier::not_equals_star_version(Version v) { return {Operator::NotEqualStar, std::move(v)}; }
VersionSpecifier VersionSpecifier::greater_than_version(Version v) { return {Operator::GreaterThan, std::move(v)}; }
VersionSpecifier VersionSpecifier::greater_than_equal_version(Version v) { return {Operator::GreaterThanEqual, std::move(v)}; }
VersionSpecifier VersionSpecifier::less_than_version(Version v) { return {Operator::LessThan, std::move(v)}; }
VersionSpecifier VersionSpecifier::less_than_equal_version(Version v) { return {Operator::LessThanEqual, std::move(v)}; }

namespace {

bool matches_prefix(const Version& candidate, const Version& prefix_ver, size_t prefix_len) {
    if (candidate.epoch() != prefix_ver.epoch()) return false;
    const auto& crel = candidate.release();
    const auto& prel = prefix_ver.release();
    for (size_t i = 0; i < prefix_len; ++i) {
        uint64_t cv = (i < crel.size()) ? crel[i] : 0;
        uint64_t pv = (i < prel.size()) ? prel[i] : 0;
        if (cv != pv) return false;
    }
    return true;
}

} // namespace

bool VersionSpecifier::contains(const Version& version) const {
    using enum Operator;
    switch (operator_) {
        case Equal:
            if (version_.is_local()) return version == version_;
            return version.without_local_copy() == version_;
        case NotEqual:
            if (version_.is_local()) return version != version_;
            return version.without_local_copy() != version_;
        case ExactEqual: {
            const std::string& rhs = !raw_arbitrary_.empty() ? raw_arbitrary_ : version_.to_string();
            const std::string lhs = !version.raw_string_.empty() ? version.raw_string_ : version.to_string();
            return iequals_ascii(lhs, rhs);
        }
        case EqualStar:
            return matches_prefix(version, version_, version_.release_len());
        case NotEqualStar:
            return !matches_prefix(version, version_, version_.release_len());
        case TildeEqual: {
            if (version.without_local_copy() < version_) return false;
            size_t prefix_len = version_.release_len() >= 2 ? version_.release_len() - 1 : version_.release_len();
            return matches_prefix(version, version_, prefix_len);
        }
        case LessThan: {
            auto v_nolocal = version.without_local_copy();
            if (v_nolocal >= version_) return false;
            // PEP 440: <1.0 исключает пререлизы и dev-релизы 1.0 (например, 1.0a1, 1.0.dev0)
            if (!version_.any_prerelease() && !version_.is_post()) {
                if (version.epoch() == version_.epoch() &&
                    compare_release(version.release(), version_.release()) == std::strong_ordering::equal) {
                    return false;
                }
            } else if (version_.is_pre() && !version_.is_dev() && !version_.is_post()) {
                if (version.epoch() == version_.epoch() &&
                    compare_release(version.release(), version_.release()) == std::strong_ordering::equal &&
                    version.pre() == version_.pre() && !version.is_post() && version.is_dev()) {
                    return false;
                }
            }
            return true;
        }
        case LessThanEqual:
            return version.without_local_copy() <= version_;
        case GreaterThan: {
            auto v_nolocal = version.without_local_copy();
            if (v_nolocal <= version_) return false;
            // PEP 440: >1.0 исключает post-релизы 1.0 (например, 1.0.post1)
            if (!version_.is_post() && !version_.is_dev()) {
                if (version.epoch() == version_.epoch() &&
                    compare_release(version.release(), version_.release()) == std::strong_ordering::equal &&
                    version.pre() == version_.pre() && version.is_post()) {
                    return false;
                }
            }
            return true;
        }
        case GreaterThanEqual:
            return version.without_local_copy() >= version_;
    }
    return false;
}

bool VersionSpecifier::has_lower_bound() const {
    using enum Operator;
    switch (operator_) {
        case Equal: case EqualStar: case TildeEqual:
        case GreaterThan: case GreaterThanEqual:
            return true;
        default:
            return false;
    }
}

std::string VersionSpecifier::to_string() const {
    if (operator_ == Operator::ExactEqual && !raw_arbitrary_.empty()) {
        return "===" + raw_arbitrary_;
    }
    std::string out = std::string(operator_str(operator_)) + version_.to_string();
    if (operator_is_star(operator_)) out += ".*";
    return out;
}

bool VersionSpecifier::operator==(const VersionSpecifier& other) const {
    if (operator_ != other.operator_) return false;
    if (operator_ == Operator::ExactEqual) return raw_arbitrary_ == other.raw_arbitrary_;
    return version_ == other.version_;
}

std::strong_ordering VersionSpecifier::operator<=>(const VersionSpecifier& other) const {
    if (auto cmp = operator_ <=> other.operator_; cmp != std::strong_ordering::equal) return cmp;
    if (operator_ == Operator::ExactEqual) return raw_arbitrary_ <=> other.raw_arbitrary_;
    return version_ <=> other.version_;
}

bool VersionSpecifier::is_simple() const { return operator_ == Operator::Equal; }
bool VersionSpecifier::is_strict() const { return operator_ == Operator::ExactEqual; }
bool VersionSpecifier::is_compatible() const { return operator_ == Operator::TildeEqual; }
std::string VersionSpecifier::operator_string() const { return std::string(operator_str(operator_)); }

// ============================================================
// VersionSpecifiers
// ============================================================

VersionSpecifiers::VersionSpecifiers(std::vector<VersionSpecifier> specs)
    : specifiers_(std::move(specs)) {}

VersionSpecifiers VersionSpecifiers::parse(std::string_view s) {
    std::vector<VersionSpecifier> specs;
    if (trim_ascii(s).empty()) return VersionSpecifiers(specs);

    std::string_view remaining = s;
    while (!remaining.empty()) {
        auto pos = remaining.find(',');
        std::string_view part = (pos != std::string_view::npos) ? remaining.substr(0, pos) : remaining;
        remaining = (pos != std::string_view::npos) ? remaining.substr(pos + 1) : std::string_view{};
        part = trim_ascii(part);
        if (!part.empty()) {
            specs.push_back(VersionSpecifier::parse(part));
        }
    }
    return VersionSpecifiers(std::move(specs));
}

bool VersionSpecifiers::contains(const Version& version) const {
    for (const auto& spec : specifiers_) {
        if (!spec.contains(version)) return false;
    }
    return true;
}

std::string VersionSpecifiers::to_string() const {
    std::ostringstream oss;
    for (size_t i = 0; i < specifiers_.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << specifiers_[i].to_string();
    }
    return oss.str();
}

std::vector<Version> VersionSpecifiers::filter(const std::vector<Version>& versions) const {
    std::vector<Version> result;
    for (const auto& v : versions) {
        if (contains(v)) result.push_back(v);
    }
    return result;
}

std::optional<Version> VersionSpecifiers::select_best(const std::vector<Version>& versions) const {
    std::optional<Version> best;
    for (const auto& v : versions) {
        if (contains(v)) {
            if (!best || v > *best) best = v;
        }
    }
    return best;
}

bool VersionSpecifiers::is_compatible_with(const VersionSpecifiers& other) const {
    auto r1 = VersionRanges::from_specifiers(*this);
    auto r2 = VersionRanges::from_specifiers(other);
    return !r1.is_disjoint(r2);
}

VersionSpecifiers VersionSpecifiers::simplify() const {
    return VersionRanges::from_specifiers(*this).to_specifiers();
}

VersionBounds VersionSpecifiers::to_bounds() const {
    VersionBounds bounds;
    auto ranges = VersionRanges::from_specifiers(*this);
    auto br = ranges.bounding_range();
    if (!br) return bounds;
    if (!br->lower.is_unbounded() && br->lower.version) {
        bounds.lower = *br->lower.version;
        bounds.lower_inclusive = br->lower.is_included();
    }
    if (!br->upper.is_unbounded() && br->upper.version) {
        bounds.upper = *br->upper.version;
        bounds.upper_inclusive = br->upper.is_included();
    }
    return bounds;
}

// ============================================================
// VersionParser (строгий разбор PEP 440)
// ============================================================

namespace detail {

VersionParser::VersionParser(std::string_view input) : input_(trim_ascii(input)) {}

Version VersionParser::parse() {
    // Пропуск необязательного префикса 'v' / 'V' (PEP 440)
    if (!is_done() && (byte() == 'v' || byte() == 'V')) {
        ++pos_;
    }

    parse_epoch_and_initial_release();

    // Пропуск опционального разделителя [-_.] перед pre/post/dev
    auto skip_sep = [&]() -> bool {
        if (!is_done() && (byte() == '.' || byte() == '-' || byte() == '_')) {
            ++pos_;
            return true;
        }
        return false;
    };

    if (!is_done()) {
        size_t saved = pos_;
        skip_sep();
        if (peek_ignore_ascii_case("alpha") || peek_ignore_ascii_case("beta") ||
            peek_ignore_ascii_case("preview") || peek_ignore_ascii_case("pre") ||
            peek_ignore_ascii_case("rc") || peek_char_ignore_case('a') ||
            peek_char_ignore_case('b') || peek_char_ignore_case('c')) {
            // Убедимся, что 'a'/'b'/'c' не является началом post/dev
            if (!peek_ignore_ascii_case("post") && !peek_ignore_ascii_case("dev")) {
                parse_pre();
            } else {
                pos_ = saved;
            }
        } else {
            pos_ = saved;
        }
    }

    if (!is_done()) {
        size_t saved = pos_;
        bool had_dash = (!is_done() && byte() == '-');
        if (had_dash) {
            ++pos_;
            if (!is_done() && std::isdigit(static_cast<unsigned char>(byte()))) {
                // Неявный post-релиз вида 1.0-1 -> 1.0.post1
                auto num = parse_number();
                post_ = num.value_or(0);
            } else {
                pos_ = saved;
            }
        }
        if (!post_.has_value() && !is_done()) {
            saved = pos_;
            skip_sep();
            if (peek_ignore_ascii_case("post") || peek_ignore_ascii_case("rev") ||
                peek_char_ignore_case('r')) {
                parse_post();
            } else {
                pos_ = saved;
            }
        }
    }

    if (!is_done()) {
        size_t saved = pos_;
        skip_sep();
        if (peek_ignore_ascii_case("dev")) {
            parse_dev();
        } else {
            pos_ = saved;
        }
    }

    if (!is_done() && byte() == '+') {
        parse_local();
    }

    if (!is_done()) {
        throw VersionParseError("Unexpected trailing characters in version: " + std::string(input_));
    }

    return into_pattern().version;
}

VersionPattern VersionParser::parse_pattern() {
    auto saved_input = input_;
    bool has_star = false;
    if (input_.ends_with(".*")) {
        has_star = true;
        input_.remove_suffix(2);
    } else if (!input_.empty() && input_.back() == '*') {
        has_star = true;
        input_.remove_suffix(1);
        if (!input_.empty() && input_.back() == '.') input_.remove_suffix(1);
    }
    Version v = parse();
    input_ = saved_input;
    return has_star ? VersionPattern::wildcard_pattern(std::move(v))
                    : VersionPattern::verbatim(std::move(v));
}

VersionPattern VersionParser::into_pattern() {
    Version v{std::move(release_)};
    v.epoch_ = epoch_;
    v.pre_ = pre_;
    v.post_ = post_;
    v.dev_ = dev_;
    v.local_ = LocalVersion{std::move(local_), LocalVersionKind::Segments};
    return wildcard_ ? VersionPattern::wildcard_pattern(std::move(v))
                     : VersionPattern::verbatim(std::move(v));
}

std::optional<VersionPattern> VersionParser::parse_fast() {
    size_t saved_pos = pos_;
    release_.clear();
    epoch_ = 0;
    pre_ = std::nullopt;
    post_ = std::nullopt;
    dev_ = std::nullopt;

    auto num = parse_number();
    if (!num) return std::nullopt;
    release_.push_back(*num);
    while (!is_done() && byte() == '.') {
        ++pos_;
        num = parse_number();
        if (!num) { pos_ = saved_pos; return std::nullopt; }
        release_.push_back(*num);
    }
    if (is_done()) return into_pattern();
    pos_ = saved_pos;
    return std::nullopt;
}

void VersionParser::parse_epoch_and_initial_release() {
    auto saved = pos_;
    auto num = parse_number();
    if (num && !is_done() && byte() == '!') {
        epoch_ = *num;
        ++pos_;
    } else {
        pos_ = saved;
    }

    num = parse_number();
    if (!num) throw VersionParseError("Expected version number in: " + std::string(input_));
    release_.push_back(*num);
    parse_rest_of_release();
}

void VersionParser::parse_rest_of_release() {
    while (!is_done() && byte() == '.') {
        size_t saved = pos_;
        ++pos_;
        auto num = parse_number();
        if (!num) {
            pos_ = saved;
            break;
        }
        release_.push_back(*num);
    }
}

bool VersionParser::parse_wildcard() {
    if (!is_done() && byte() == '*') {
        ++pos_;
        wildcard_ = true;
        return true;
    }
    return false;
}

void VersionParser::parse_pre() {
    PrereleaseKind kind;
    if (peek_ignore_ascii_case("alpha")) {
        kind = PrereleaseKind::Alpha;
        pos_ += 5;
    } else if (peek_char_ignore_case('a')) {
        kind = PrereleaseKind::Alpha;
        pos_ += 1;
    } else if (peek_ignore_ascii_case("beta")) {
        kind = PrereleaseKind::Beta;
        pos_ += 4;
    } else if (peek_char_ignore_case('b')) {
        kind = PrereleaseKind::Beta;
        pos_ += 1;
    } else if (peek_ignore_ascii_case("preview")) {
        kind = PrereleaseKind::Rc;
        pos_ += 7;
    } else if (peek_ignore_ascii_case("pre")) {
        kind = PrereleaseKind::Rc;
        pos_ += 3;
    } else if (peek_ignore_ascii_case("rc")) {
        kind = PrereleaseKind::Rc;
        pos_ += 2;
    } else if (peek_char_ignore_case('c')) {
        kind = PrereleaseKind::Rc;
        pos_ += 1;
    } else {
        return;
    }

    if (!is_done() && (byte() == '.' || byte() == '-' || byte() == '_')) {
        ++pos_;
    }
    uint64_t number = parse_number().value_or(0);
    pre_ = Prerelease{kind, number};
}

void VersionParser::parse_post() {
    if (peek_ignore_ascii_case("post")) {
        pos_ += 4;
    } else if (peek_ignore_ascii_case("rev")) {
        pos_ += 3;
    } else if (peek_char_ignore_case('r')) {
        pos_ += 1;
    } else if (!is_done() && byte() == '-') {
        pos_ += 1;
    } else {
        return;
    }
    if (!is_done() && (byte() == '.' || byte() == '-' || byte() == '_')) {
        ++pos_;
    }
    post_ = parse_number().value_or(0);
}

void VersionParser::parse_dev() {
    if (!peek_ignore_ascii_case("dev")) return;
    pos_ += 3;
    if (!is_done() && (byte() == '.' || byte() == '-' || byte() == '_')) {
        ++pos_;
    }
    dev_ = parse_number().value_or(0);
}

void VersionParser::parse_local() {
    if (!is_done() && byte() == '+') ++pos_;
    if (is_done()) throw VersionParseError("Empty local version segment in: " + std::string(input_));

    while (!is_done()) {
        std::string raw;
        while (!is_done() && byte() != '.' && byte() != '-' && byte() != '_') {
            unsigned char ch = byte();
            if (!std::isalnum(ch)) {
                throw VersionParseError("Invalid character in local version: " + std::string(input_));
            }
            raw.push_back(static_cast<char>(std::tolower(ch)));
            ++pos_;
        }
        if (raw.empty()) {
            throw VersionParseError("Empty segment in local version: " + std::string(input_));
        }
        bool all_digits = std::all_of(raw.begin(), raw.end(), [](unsigned char c) {
            return std::isdigit(c) != 0;
        });
        if (all_digits) {
            uint64_t val = 0;
            for (char c : raw) val = val * 10 + static_cast<uint64_t>(c - '0');
            local_.push_back(LocalSegment{val});
        } else {
            local_.push_back(LocalSegment{std::move(raw)});
        }
        if (!is_done() && (byte() == '.' || byte() == '-' || byte() == '_')) {
            ++pos_;
            if (is_done()) {
                throw VersionParseError("Trailing separator in local version: " + std::string(input_));
            }
        }
    }
}

std::optional<uint64_t> VersionParser::parse_number() {
    if (is_done() || !std::isdigit(static_cast<unsigned char>(byte()))) return std::nullopt;
    uint64_t val = 0;
    while (!is_done() && std::isdigit(static_cast<unsigned char>(byte()))) {
        val = val * 10 + static_cast<uint64_t>(byte() - '0');
        ++pos_;
    }
    return val;
}

void VersionParser::bump_while(auto predicate) {
    while (!is_done() && predicate(byte())) ++pos_;
}

bool VersionParser::bump_if(std::string_view s) {
    if (pos_ + s.size() > input_.size()) return false;
    if (input_.substr(pos_, s.size()) == s) { pos_ += s.size(); return true; }
    return false;
}

bool VersionParser::bump_if_char(char c) {
    if (!is_done() && static_cast<char>(byte()) == c) { ++pos_; return true; }
    return false;
}

int VersionParser::bump_if_string_set(const std::vector<std::string_view>& strings) {
    for (size_t i = 0; i < strings.size(); ++i) {
        if (bump_if(strings[i])) return static_cast<int>(i);
    }
    return -1;
}

std::optional<uint8_t> VersionParser::bump_if_byte_set(const std::vector<uint8_t>& bytes) {
    for (auto b : bytes) {
        if (!is_done() && byte() == b) { ++pos_; return b; }
    }
    return std::nullopt;
}

void VersionParser::unbump() { if (pos_ > 0) --pos_; }
void VersionParser::reset(size_t offset) { pos_ = offset; }
uint8_t VersionParser::byte() const { return static_cast<uint8_t>(input_[pos_]); }
bool VersionParser::is_done() const { return pos_ >= input_.size(); }

bool VersionParser::starts_with_ignore_ascii_case(std::string_view needle, std::string_view haystack) const {
    if (needle.size() > haystack.size()) return false;
    return iequals_ascii(needle, haystack.substr(0, needle.size()));
}

uint64_t VersionParser::parse_u64(std::span<const uint8_t> digits) {
    uint64_t val = 0;
    for (auto d : digits) val = val * 10 + static_cast<uint64_t>(d - '0');
    return val;
}

bool VersionParser::peek_ignore_ascii_case(std::string_view s) const {
    if (pos_ + s.size() > input_.size()) return false;
    return starts_with_ignore_ascii_case(s, input_.substr(pos_));
}

bool VersionParser::peek_char_ignore_case(char c) const {
    if (is_done()) return false;
    return std::tolower(static_cast<unsigned char>(byte())) ==
           std::tolower(static_cast<unsigned char>(c));
}

char VersionParser::peek_non_space() const {
    size_t p = pos_;
    while (p < input_.size() && std::isspace(static_cast<unsigned char>(input_[p]))) ++p;
    return p < input_.size() ? input_[p] : '\0';
}

} // namespace detail

} // namespace yv
