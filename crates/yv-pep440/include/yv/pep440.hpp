#pragma once
// yv-pep440: PEP 440 version parsing and matching
// C++20 translation of uv-pep440 from uv (Rust)
//
// Core functionality:
//   - Version parsing: "1.2.3.post1.dev2+local", "4!5.6.7-a8.post9.dev0"
//   - Version ordering (total order per PEP 440)
//   - VersionSpecifier: operator + version (==, !=, <, <=, >, >=, ~=, ===)
//   - VersionSpecifiers: comma-separated list of specifiers
//   - Star matching (== 1.2.*, != 1.2.*)
//   - Compatible release (~=)
//   - Local version identifiers
//   - Pre-release, post-release, dev-release handling

#include <algorithm>
#include <cassert>
#include <cctype>
#include <compare>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

namespace yv {

// ============================================================================
// Operator
// ============================================================================

/// One of ~= == != <= >= < > ===
enum class Operator : uint8_t {
    Equal,            // == 1.2.3
    EqualStar,        // == 1.2.*
    ExactEqual,       // === (discouraged, arbitrary equality)
    NotEqual,         // != 1.2.3
    NotEqualStar,     // != 1.2.*
    TildeEqual,       // ~=
    LessThan,         // <
    LessThanEqual,    // <=
    GreaterThan,      // >
    GreaterThanEqual, // >=
};

inline constexpr std::string_view operator_str(Operator op) {
    using enum Operator;
    switch (op) {
    case Equal:            return "==";
    case EqualStar:        return "==";
    case ExactEqual:       return "===";
    case NotEqual:         return "!=";
    case NotEqualStar:     return "!=";
    case TildeEqual:       return "~=";
    case LessThan:         return "<";
    case LessThanEqual:    return "<=";
    case GreaterThan:      return ">";
    case GreaterThanEqual:  return ">=";
    }
    return "??";
}

inline std::optional<Operator> negate_operator(Operator op) {
    using enum Operator;
    switch (op) {
    case Equal:            return NotEqual;
    case EqualStar:        return NotEqualStar;
    case ExactEqual:       return NotEqual;
    case NotEqual:         return Equal;
    case NotEqualStar:     return EqualStar;
    case TildeEqual:       return std::nullopt; // ~= has no simple negation
    case LessThan:         return GreaterThanEqual;
    case LessThanEqual:    return GreaterThan;
    case GreaterThan:      return LessThanEqual;
    case GreaterThanEqual: return LessThan;
    }
    return std::nullopt;
}

inline bool operator_is_local_compatible(Operator op) {
    using enum Operator;
    return !(op == GreaterThan || op == GreaterThanEqual ||
             op == LessThan || op == LessThanEqual ||
             op == TildeEqual || op == EqualStar || op == NotEqualStar);
}

inline std::optional<Operator> operator_to_star(Operator op) {
    using enum Operator;
    switch (op) {
    case Equal:    return EqualStar;
    case NotEqual: return NotEqualStar;
    default:       return std::nullopt;
    }
}

inline bool operator_is_star(Operator op) {
    return op == Operator::EqualStar || op == Operator::NotEqualStar;
}

inline std::optional<Operator> parse_operator(std::string_view s) {
    if (s == "==")  return Operator::Equal;
    if (s == "===") return Operator::ExactEqual;
    if (s == "!=")  return Operator::NotEqual;
    if (s == "~=")  return Operator::TildeEqual;
    if (s == "<")   return Operator::LessThan;
    if (s == "<=")  return Operator::LessThanEqual;
    if (s == ">")   return Operator::GreaterThan;
    if (s == ">=")  return Operator::GreaterThanEqual;
    return std::nullopt;
}

// ============================================================================
// Prerelease
// ============================================================================

enum class PrereleaseKind : uint8_t { Alpha, Beta, Rc };

inline std::string prerelease_kind_str(PrereleaseKind kind) {
    using enum PrereleaseKind;
    switch (kind) {
    case Alpha: return "a";
    case Beta:  return "b";
    case Rc:    return "rc";
    }
    return "?";
}

struct Prerelease {
    PrereleaseKind kind{PrereleaseKind::Alpha};
    uint64_t number{0};

    /// Строковое представление пререлиза в каноническом формате PEP 440 (`a1`, `b2`, `rc3`).
    std::string to_string() const {
        return prerelease_kind_str(kind) + std::to_string(number);
    }

    /// Разобрать суффикс пререлиза (`a`, `alpha`, `b`, `beta`, `c`, `rc`, `pre`, `preview` + номер).
    static std::optional<Prerelease> parse(std::string_view s) {
        if (s.empty()) return std::nullopt;
        std::string lower;
        lower.reserve(s.size());
        for (unsigned char ch : s) {
            if (ch == '.' || ch == '-' || ch == '_') continue;
            lower.push_back(static_cast<char>(std::tolower(ch)));
        }
        if (lower.empty()) return std::nullopt;
        PrereleaseKind k{};
        std::size_t pos = 0;
        if (lower.starts_with("alpha")) { k = PrereleaseKind::Alpha; pos = 5; }
        else if (lower.starts_with("a")) { k = PrereleaseKind::Alpha; pos = 1; }
        else if (lower.starts_with("beta")) { k = PrereleaseKind::Beta; pos = 4; }
        else if (lower.starts_with("b")) { k = PrereleaseKind::Beta; pos = 1; }
        else if (lower.starts_with("preview")) { k = PrereleaseKind::Rc; pos = 7; }
        else if (lower.starts_with("pre")) { k = PrereleaseKind::Rc; pos = 3; }
        else if (lower.starts_with("rc")) { k = PrereleaseKind::Rc; pos = 2; }
        else if (lower.starts_with("c")) { k = PrereleaseKind::Rc; pos = 1; }
        else return std::nullopt;

        uint64_t num = 0;
        if (pos < lower.size()) {
            for (std::size_t i = pos; i < lower.size(); ++i) {
                if (!std::isdigit(static_cast<unsigned char>(lower[i]))) return std::nullopt;
                num = num * 10 + static_cast<uint64_t>(lower[i] - '0');
            }
        }
        return Prerelease{k, num};
    }

    auto operator<=>(const Prerelease&) const = default;
    bool operator==(const Prerelease&) const = default;
};

// ============================================================================
// LocalSegment
// ============================================================================

/// A part of the local version identifier (after +).
/// Numeric segments compare greater than string segments.
struct LocalSegment {
    std::variant<uint64_t, std::string> value;

    bool is_number() const { return std::holds_alternative<uint64_t>(value); }
    bool is_string() const { return std::holds_alternative<std::string>(value); }

    uint64_t as_number() const { return std::get<uint64_t>(value); }
    const std::string& as_string() const { return std::get<std::string>(value); }

    auto operator<=>(const LocalSegment& other) const {
        bool a_num = is_number(), b_num = other.is_number();
        if (a_num && b_num)
            return as_number() <=> other.as_number();
        if (!a_num && !b_num)
            return as_string() <=> other.as_string();
        // Numeric compares greater than string
        return a_num ? std::strong_ordering::greater : std::strong_ordering::less;
    }
    bool operator==(const LocalSegment& other) const = default;
};

// ============================================================================
// LocalVersion / LocalVersionSlice
// ============================================================================

enum class LocalVersionKind : uint8_t { Segments, Max };

struct LocalVersion {
    std::vector<LocalSegment> segments;
    LocalVersionKind kind{LocalVersionKind::Segments};

    static LocalVersion empty() { return LocalVersion{}; }
    static LocalVersion max_version() {
        LocalVersion lv;
        lv.kind = LocalVersionKind::Max;
        return lv;
    }
    bool is_empty() const { return kind == LocalVersionKind::Segments && segments.empty(); }
    bool is_max() const { return kind == LocalVersionKind::Max; }

    auto operator<=>(const LocalVersion& other) const {
        if (is_max() && other.is_max()) return std::strong_ordering::equal;
        if (is_max()) return std::strong_ordering::greater;
        if (other.is_max()) return std::strong_ordering::less;
        return segments <=> other.segments;
    }
    bool operator==(const LocalVersion& other) const = default;
};

// ============================================================================
// Version (core type)
// ============================================================================

// Forward declarations
namespace detail { class VersionParser; }

/// A PEP 440 version number such as "1.2.3" or "4!5.6.7-a8.post9.dev0".
///
/// The ordering implemented by operator<=> is the total order per PEP 440.
/// Note: sorting order differs from specifier matching due to local version
/// semantics and pre-release exclusion rules.
class Version {
public:
    // --- Конструкторы и фабрики ---
    Version();
    explicit Version(std::vector<uint64_t> release);

    static Version parse(std::string_view s);
    static std::optional<Version> try_parse(std::string_view s);
    static Version from_str_with_lenient(std::string_view s);
    static Version min_version();
    static Version max_version();
    static Version min_sentinel(uint64_t epoch, std::vector<uint64_t> release);
    static Version max_sentinel(uint64_t epoch, std::vector<uint64_t> release);

    // --- Методы-строители ---
    Version& with_epoch(uint64_t e);
    Version& with_pre(std::optional<Prerelease> p);
    Version& with_post(std::optional<uint64_t> p);
    Version& with_dev(std::optional<uint64_t> d);
    Version& with_local(LocalVersion lv);
    Version& without_local();
    Version with_release(std::vector<uint64_t> release) const;
    Version without_local_copy() const;

    // --- Методы доступа ---
    uint64_t epoch() const;
    const std::vector<uint64_t>& release() const { return release_; }
    uint64_t major() const noexcept { return release_.size() > 0 ? release_[0] : 0; }
    uint64_t minor() const noexcept { return release_.size() > 1 ? release_[1] : 0; }
    uint64_t patch() const noexcept { return release_.size() > 2 ? release_[2] : 0; }
    std::vector<uint64_t> release_numbers() const;
    size_t release_len() const;
    std::optional<Prerelease> pre() const;
    std::optional<uint64_t> post() const;
    std::optional<uint64_t> dev() const;
    const LocalVersion& local() const;

    bool is_pre() const { return pre_.has_value(); }
    bool is_dev() const { return dev_.has_value(); }
    bool is_post() const { return post_.has_value(); }
    bool is_local() const { return !local_.is_empty(); }
    bool any_prerelease() const { return is_pre() || is_dev(); }
    bool is_stable() const { return !is_pre() && !is_dev(); }

    // --- Модификаторы ---
    Version only_release() const;
    Version only_release_trimmed() const;
    Version without_trailing_zeros() const;

    // --- Порядок и хэширование (PEP 440) ---
    std::strong_ordering operator<=>(const Version& other) const;
    bool operator==(const Version& other) const;
    uint64_t cache_key_hash() const;

    // --- Строковое представление ---
    std::string to_string() const;

    bool operator==(const VersionSpecifiers& other) const = default;
    std::strong_ordering operator<=>(const VersionSpecifiers& other) const = default;
    std::string to_pep440_string() const;
    std::string to_short_string() const;

private:
    uint64_t epoch_{0};
    std::vector<uint64_t> release_;
    std::optional<Prerelease> pre_;
    std::optional<uint64_t> post_;
    std::optional<uint64_t> dev_;
    LocalVersion local_;

    // Внутренние граничные маркеры (min/max) для точных интервалов VersionRanges
    bool is_min_sentinel_{false};
    bool is_max_sentinel_{false};
    std::string raw_string_;

    friend class detail::VersionParser;
    friend class VersionSpecifier;
    friend class VersionRanges;
};

// ============================================================================
// Version comparison helpers
// ============================================================================

/// Compare release segments, padding shorter with zeros.
inline std::strong_ordering compare_release(std::span<const uint64_t> a,
                                              std::span<const uint64_t> b) {
    size_t max_len = std::max(a.size(), b.size());
    for (size_t i = 0; i < max_len; ++i) {
        uint64_t av = (i < a.size()) ? a[i] : 0;
        uint64_t bv = (i < b.size()) ? b[i] : 0;
        auto cmp = av <=> bv;
        if (cmp != std::strong_ordering::equal) return cmp;
    }
    return std::strong_ordering::equal;
}

// ============================================================================
// VersionPattern
// ============================================================================

/// A version pattern as used in version specifiers.
/// Supports optional trailing wildcard (*) like "1.2.*".
struct VersionPattern {
    Version version;
    bool wildcard{false};

    static VersionPattern verbatim(Version v) { return {std::move(v), false}; }
    static VersionPattern wildcard_pattern(Version v) { return {std::move(v), true}; }

    bool is_wildcard() const { return wildcard; }
    Version into_version() && { return std::move(version); }
    const Version& get_version() const { return version; }
};

// ============================================================================
// VersionBounds — forward decl (defined after VersionSpecifiers)
// ============================================================================
struct VersionBounds;

// ============================================================================
// VersionSpecifier
// ============================================================================

/// A single version specifier such as ">=1.2.3" or "== 4.1.*".
class VersionSpecifier {
public:
    VersionSpecifier() : operator_(Operator::Equal) {}
    VersionSpecifier(Operator op, Version ver);

    static VersionSpecifier parse(std::string_view s);
    static std::optional<VersionSpecifier> from_pattern(Operator op, const VersionPattern& pattern);

    // Convenience constructors
    static VersionSpecifier equals_version(Version v);
    static VersionSpecifier equals_star_version(Version v);
    static VersionSpecifier not_equals_version(Version v);
    static VersionSpecifier not_equals_star_version(Version v);
    static VersionSpecifier greater_than_version(Version v);
    static VersionSpecifier greater_than_equal_version(Version v);
    static VersionSpecifier less_than_version(Version v);
    static VersionSpecifier less_than_equal_version(Version v);

    // Accessors
    Operator get_operator() const { return operator_; }
    const Version& get_version() const { return version_; }
    bool any_prerelease() const { return version_.any_prerelease(); }

    /// Does the given version satisfy this specifier?
    bool contains(const Version& version) const;

    /// For !~= splitting: has_lower_bound
    bool has_lower_bound() const;

    void set_operator(Operator op) { operator_ = op; }
    void set_version(Version v) { version_ = std::move(v); }

    // Query methods
    bool is_simple() const;
    bool is_strict() const;
    bool is_compatible() const;
    Version version() const { return version_; }
    std::string operator_string() const;

    std::string to_string() const;

    bool operator==(const VersionSpecifiers& other) const = default;
    std::strong_ordering operator<=>(const VersionSpecifiers& other) const = default;

    bool operator==(const VersionSpecifier& other) const;
    std::strong_ordering operator<=>(const VersionSpecifier& other) const;

private:
    Operator operator_;
    Version version_;
    std::string raw_arbitrary_;
};

// ============================================================================
// VersionSpecifiers (list of specifiers)
// ============================================================================

/// Comma-separated list of version specifiers, e.g. ">=1.16, <2.0".
class VersionSpecifiers {
public:
    VersionSpecifiers() = default;
    explicit VersionSpecifiers(std::vector<VersionSpecifier> specs);

    static VersionSpecifiers empty() { return VersionSpecifiers(); }
    static VersionSpecifiers parse(std::string_view s);

    bool contains(const Version& version) const;
    bool is_empty() const { return specifiers_.empty(); }
    size_t size() const { return specifiers_.size(); }
    auto begin() const { return specifiers_.begin(); }
    auto end() const { return specifiers_.end(); }

    std::string to_string() const;

    bool operator==(const VersionSpecifiers& other) const = default;
    std::strong_ordering operator<=>(const VersionSpecifiers& other) const = default;

    // Extended operations
    std::vector<Version> filter(const std::vector<Version>& versions) const;
    std::optional<Version> select_best(const std::vector<Version>& versions) const;
    bool is_compatible_with(const VersionSpecifiers& other) const;
    VersionSpecifiers simplify() const;
    VersionBounds to_bounds() const;

private:
    std::vector<VersionSpecifier> specifiers_;
};

// ============================================================================
// Error types
// ============================================================================

struct VersionParseError : std::runtime_error {
    VersionParseError(const std::string& msg) : std::runtime_error(msg) {}
};

struct VersionSpecifierParseError : std::runtime_error {
    VersionSpecifierParseError(const std::string& msg) : std::runtime_error(msg) {}
};

struct VersionSpecifierBuildError : std::runtime_error {
    VersionSpecifierBuildError(const std::string& msg) : std::runtime_error(msg) {}
};

// ============================================================================
// Internal parser (exposed for testing)
// ============================================================================

namespace detail {

/// Hand-written ASCII-only version parser that avoids UTF-8 overhead.
/// Parses "1.2.3.post1.dev2+local" -> Version
class VersionParser {
public:
    explicit VersionParser(std::string_view input);

    /// Parse a verbatim version (no wildcards allowed).
    Version parse();

    /// Parse a version pattern (wildcard * allowed at end).
    VersionPattern parse_pattern();

private:
    std::string_view input_;
    size_t pos_{0};

    uint64_t epoch_{0};
    std::vector<uint64_t> release_;
    std::optional<Prerelease> pre_;
    std::optional<uint64_t> post_;
    std::optional<uint64_t> dev_;
    std::vector<LocalSegment> local_;
    bool wildcard_{false};

    // Fast path: try to parse "w[.x[.y[.z]]]" (most common case)
    std::optional<VersionPattern> parse_fast();

    void parse_epoch_and_initial_release();
    void parse_rest_of_release();
    bool parse_wildcard();
    void parse_pre();
    void parse_post();
    void parse_dev();
    void parse_local();

    std::optional<uint64_t> parse_number();

    void bump_while(auto predicate);
    bool bump_if(std::string_view s);
    bool bump_if_char(char c);
    int bump_if_string_set(const std::vector<std::string_view>& strings);
    std::optional<uint8_t> bump_if_byte_set(const std::vector<uint8_t>& bytes);
    void unbump();
    void reset(size_t offset);
    uint8_t byte() const;
    bool is_done() const;

    VersionPattern into_pattern();

    // Helpers
    bool starts_with_ignore_ascii_case(std::string_view needle, std::string_view haystack) const;
    uint64_t parse_u64(std::span<const uint8_t> digits);

    // Additional parser helpers
    bool peek_ignore_ascii_case(std::string_view s) const;
    bool peek_char_ignore_case(char c) const;
    char peek_non_space() const;
};

} // namespace detail

// ============================================================================
// VersionBounds — extracted from VersionSpecifiers
// ============================================================================

struct VersionBounds {
    std::optional<Version> lower;
    std::optional<Version> upper;
    bool lower_inclusive{true};
    bool upper_inclusive{false};
};

// ============================================================================
// Free functions
// ============================================================================

/// Преобразовать локальную версию в строковое представление.
std::string local_version_to_string(const LocalVersion& lv);

} // namespace yv

#include "yv/pep440/version_ranges.hpp"

namespace std {
template <>
struct hash<yv::Version> {
    size_t operator()(const yv::Version& v) const noexcept {
        return static_cast<size_t>(v.cache_key_hash());
    }
};
} // namespace std
