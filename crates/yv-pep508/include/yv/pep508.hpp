#pragma once
// yv-pep508: PEP 508 dependency specifier parsing
// C++20 translation of uv-pep508 from uv (Rust)
//
// Core functionality:
//   - Parse "numpy>=1.20,<2; sys_platform=='linux' and python_version>='3.10'"
//   - Requirement struct: name, extras, version spec, markers
//   - MarkerTree: canonical AND/OR boolean expressions for environment markers
//   - MarkerEnvironment: target platform info for marker evaluation
//   - Marker parsing: version comparisons, string comparisons, extra checks

#include <algorithm>
#include <cctype>
#include <compare>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

// Dependency: yv-pep440 for version parsing/comparison
#include "yv/pep440.hpp"

namespace yv {

// ============================================================================
// Marker types (environment marker expressions)
// ============================================================================

/// Environment markers with PEP 440 version values.
enum class MarkerValueVersion : uint8_t {
    ImplementationVersion,
    PythonFullVersion,
    PythonVersion,
};

inline std::string_view marker_version_str(MarkerValueVersion v) {
    using enum MarkerValueVersion;
    switch (v) {
    case ImplementationVersion: return "implementation_version";
    case PythonFullVersion:       return "python_full_version";
    case PythonVersion:          return "python_version";
    }
    return "?";
}

/// Environment markers with string values.
enum class MarkerValueString : uint8_t {
    ImplementationName,
    OsName,
    OsNameDeprecated,
    PlatformMachine,
    PlatformMachineDeprecated,
    PlatformPythonImplementation,
    PlatformPythonImplementationDeprecated,
    PythonImplementationDeprecated,
    PlatformRelease,
    PlatformSystem,
    PlatformVersion,
    PlatformVersionDeprecated,
    SysPlatform,
    SysPlatformDeprecated,
};

inline std::string_view marker_string_normalized(MarkerValueString v) {
    using enum MarkerValueString;
    switch (v) {
    case ImplementationName:
    case PythonImplementationDeprecated:
    case PlatformPythonImplementationDeprecated:
    case PlatformPythonImplementation:
        return "platform_python_implementation";
    case OsName: case OsNameDeprecated: return "os_name";
    case PlatformMachine: case PlatformMachineDeprecated: return "platform_machine";
    case PlatformRelease: return "platform_release";
    case PlatformSystem: return "platform_system";
    case PlatformVersion: case PlatformVersionDeprecated: return "platform_version";
    case SysPlatform: case SysPlatformDeprecated: return "sys_platform";
    }
    return "?";
}

/// List-type markers (exclusively 'in' / 'not in' operators).
enum class MarkerValueList : uint8_t {
    Extras,
    DependencyGroups,
};

inline std::string_view marker_list_str(MarkerValueList v) {
    using enum MarkerValueList;
    switch (v) {
    case Extras: return "extras";
    case DependencyGroups: return "dependency_groups";
    }
    return "?";
}

/// A marker value: a known environment key, 'extra', or a quoted string.
struct MarkerValue {
    std::variant<
        MarkerValueVersion,
        MarkerValueString,
        MarkerValueList,
        std::monostate,       // "extra"
        std::string            // quoted string value
    > value;

    bool is_env_version() const { return std::holds_alternative<MarkerValueVersion>(value); }
    bool is_env_string() const  { return std::holds_alternative<MarkerValueString>(value); }
    bool is_env_list() const    { return std::holds_alternative<MarkerValueList>(value); }
    bool is_extra() const       { return std::holds_alternative<std::monostate>(value); }
    bool is_quoted_string() const{ return std::holds_alternative<std::string>(value); }

    MarkerValueVersion as_env_version() const { return std::get<MarkerValueVersion>(value); }
    MarkerValueString as_env_string() const   { return std::get<MarkerValueString>(value); }
    MarkerValueList as_env_list() const       { return std::get<MarkerValueList>(value); }
    const std::string& as_quoted_string() const { return std::get<std::string>(value); }

    static std::optional<MarkerValue> from_keyword(std::string_view s);

    std::string to_string() const;
};

/// Marker comparison operator.
enum class MarkerOperator : uint8_t {
    Equal, GreaterThan, GreaterEqual, LessThan, LessEqual, TildeEqual, NotEqual,
    In, NotIn, Contains, NotContains,  // Contains/NotContains are internal (inverted In/NotIn)
};

std::optional<MarkerOperator> parse_marker_operator(std::string_view s);
std::string_view marker_operator_str(MarkerOperator op);
MarkerOperator invert_marker_operator(MarkerOperator op);
inline std::ostream& operator<<(std::ostream& os, MarkerOperator op) {
    return os << marker_operator_str(op);
}
std::optional<MarkerOperator> negate_marker_operator(MarkerOperator op);
std::optional<Operator> marker_op_to_pep440(MarkerOperator op);

/// Extra operator (== or != for extras).
enum class ExtraOperator : uint8_t { Equal, NotEqual };

inline ExtraOperator negate_extra_op(ExtraOperator op) {
    return op == ExtraOperator::Equal ? ExtraOperator::NotEqual : ExtraOperator::Equal;
}

/// Container operator (in / not in for lists).
enum class ContainerOperator : uint8_t { In, NotIn };

inline std::optional<ContainerOperator> container_op_from_marker(MarkerOperator op) {
    if (op == MarkerOperator::In) return ContainerOperator::In;
    if (op == MarkerOperator::NotIn) return ContainerOperator::NotIn;
    return std::nullopt;
}

/// A single marker expression, e.g. "python_version > '3.8'".
struct MarkerExpression {
    enum class Kind {
        Version,
        VersionIn,
        String,
        List,
        Extra,
    };

    Kind kind;

    // Version key (for Kind::Version, Kind::VersionIn)
    MarkerValueVersion version_key{};
    // Version specifier (for Kind::Version)
    VersionSpecifier version_spec;
    // Version list (for Kind::VersionIn)
    std::vector<Version> version_list;
    ContainerOperator container_op{ContainerOperator::In};

    // String key (for Kind::String)
    MarkerValueString string_key{};

    // Operator (for Kind::String)
    MarkerOperator string_operator{MarkerOperator::Equal};
    // String value (for Kind::String)
    std::string string_value;

    // List pair (for Kind::List)
    MarkerValueList list_key{};
    std::string list_value;
    ContainerOperator list_operator{ContainerOperator::In};

    // Extra (for Kind::Extra)
    std::string extra_name;
    ExtraOperator extra_operator{ExtraOperator::Equal};

    static MarkerExpression make_version(MarkerValueVersion key, VersionSpecifier spec) {
        MarkerExpression e;
        e.kind = Kind::Version;
        e.version_key = key;
        e.version_spec = std::move(spec);
        return e;
    }
    static MarkerExpression make_string(MarkerValueString key, MarkerOperator op,
                                         std::string value) {
        MarkerExpression e;
        e.kind = Kind::String;
        e.string_key = key;
        e.string_operator = op;
        e.string_value = std::move(value);
        return e;
    }
    static MarkerExpression make_extra(std::string name, ExtraOperator op) {
        MarkerExpression e;
        e.kind = Kind::Extra;
        e.extra_name = std::move(name);
        e.extra_operator = op;
        return e;
    }

    std::string to_string() const;
    bool operator==(const MarkerExpression&) const = default;
};

// ============================================================================
// MarkerEnvironment
// ============================================================================

/// Information about the target Python interpreter/environment
/// used for evaluating marker expressions.
struct MarkerEnvironment {
    std::string implementation_name;
    Version implementation_version;
    std::string os_name;
    std::string platform_machine;
    std::string platform_python_implementation;
    std::string platform_release;
    std::string platform_system;
    std::string platform_version;
    Version python_full_version;
    Version python_version;
    std::string sys_platform;

    const Version& get_version(MarkerValueVersion key) const;
    std::string_view get_string(MarkerValueString key) const;

    /// Автоопределение текущего окружения хоста.
    static MarkerEnvironment current();

    bool operator==(const MarkerEnvironment&) const = default;
};

/// Builder for MarkerEnvironment with string version inputs.
struct MarkerEnvironmentBuilder {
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

    std::optional<MarkerEnvironment> build() const;
};

// ============================================================================
// MarkerTree
// ============================================================================

/// A canonical representation of a boolean AND/OR tree of marker expressions.
///
/// Marker trees use an interned DAG (directed acyclic graph) representation
/// via unique IDs for efficient algebraic operations.
class MarkerTree {
public:
    /// Пустое (всегда истинное) дерево маркеров.
    MarkerTree() : id_(true_id()) {}

    /// Всегда истинный маркер.
    static MarkerTree always_true() { return MarkerTree(true_id()); }
    static MarkerTree TRUE() { return always_true(); }
    /// Всегда ложный (невыполнимый) маркер.
    static MarkerTree always_false() { return MarkerTree(false_id()); }
    static MarkerTree FALSE() { return always_false(); }
    /// Дерево для одиночного выражения.
    static MarkerTree expression(const MarkerExpression& expr);

    bool is_true() const { return id_ == true_id(); }
    bool is_false() const { return id_ == false_id(); }

    /// Логическое отрицание с каноническим упрощением.
    MarkerTree negate() const;

    /// Конъюнкция (AND) на месте и функционально.
    void and_with(const MarkerTree& other);
    MarkerTree and_tree(const MarkerTree& other) const {
        MarkerTree copy = *this;
        copy.and_with(other);
        return copy;
    }

    /// Дизъюнкция (OR) на месте и функционально.
    void or_with(const MarkerTree& other);
    MarkerTree or_tree(const MarkerTree& other) const {
        MarkerTree copy = *this;
        copy.or_with(other);
        return copy;
    }

    /// Проверка непересекаемости (this AND other == FALSE).
    bool is_disjoint(const MarkerTree& other) const;

    /// Проверка логического следования (this => other, т.е. this AND !other == FALSE).
    bool implies(const MarkerTree& other) const;

    /// Упрощение маркера при известных активных extras.
    MarkerTree simplify_extras(const std::vector<std::string>& extras) const;
    /// Упрощение маркера при известных отключённых extras.
    MarkerTree simplify_not_extras(const std::vector<std::string>& extras) const;
    /// Упрощение по границам версий Python [lower, upper).
    MarkerTree simplify_python_versions(const std::optional<Version>& lower,
                                        const std::optional<Version>& upper) const;
    /// Удалить все условия на extra.
    MarkerTree without_extras() const;
    /// Оставить только условия на extra.
    MarkerTree only_extras() const;
    /// Извлечь имя extra верхнего уровня (если единственное).
    std::optional<std::string> top_level_extra_name() const;
    /// Извлечь все имена extra верхнего уровня.
    std::vector<std::string> top_level_extra_names() const;

    /// Вычислить маркер для заданного окружения, extras и (опционально) dependency groups.
    bool evaluate(const MarkerEnvironment& env,
                  const std::vector<std::string>& extras,
                  const std::vector<std::string>& groups = {}) const;

    /// Каноническое строковое представление (std::nullopt для always_true).
    std::optional<std::string> try_to_string() const;

    /// Разбор строки маркеров PEP 508.
    static MarkerTree parse(std::string_view s);

    /// Разбор маркеров с пользовательским репортером предупреждений.
    static MarkerTree parse_with_reporter(std::string_view s,
                                           std::function<void(std::string, std::string)> reporter);

    uint64_t hash() const noexcept { return id_; }
    bool operator==(const MarkerTree& other) const { return id_ == other.id_; }
    bool operator!=(const MarkerTree& other) const { return id_ != other.id_; }
    std::strong_ordering operator<=>(const MarkerTree& other) const { return id_ <=> other.id_; }

private:
    uint64_t id_;

    static uint64_t true_id() { return 0; }
    static uint64_t false_id() { return 1; }

    explicit MarkerTree(uint64_t id) : id_(id) {}
};

/// Вербатимный URL зависимости (PEP 508 `@ <url>`).
struct VerbatimUrl {
    std::string raw;
    std::string normalized;

    static VerbatimUrl parse(std::string_view s);
    const std::string& as_str() const { return raw; }
    bool operator==(const VerbatimUrl& other) const { return normalized == other.normalized; }
};

/// Либо спецификатор версий, либо прямой URL.
struct VersionOrUrl {
    std::variant<VersionSpecifiers, VerbatimUrl> value;

    bool is_version() const { return std::holds_alternative<VersionSpecifiers>(value); }
    bool is_url() const { return std::holds_alternative<VerbatimUrl>(value); }
    const VersionSpecifiers& version_specifiers() const { return std::get<VersionSpecifiers>(value); }
    const VerbatimUrl& url() const { return std::get<VerbatimUrl>(value); }
};

/// Спецификатор зависимости PEP 508 (с поддержкой прямых URL `@ ...` и маркеров `; ...`).
struct Requirement {
    std::string name;
    std::vector<std::string> extras;
    std::optional<VersionSpecifiers> version_spec;
    MarkerTree marker;
    std::optional<std::string> url;

    bool evaluate_markers(const MarkerEnvironment& env,
                          const std::vector<std::string>& extras_arg,
                          const std::vector<std::string>& groups = {}) const {
        return marker.evaluate(env, extras_arg, groups);
    }

    std::string to_string() const;

    static Requirement parse(std::string_view s);

    bool operator==(const Requirement&) const = default;
};

// ============================================================================
// Error types
// ============================================================================

struct Pep508Error : std::runtime_error {
    size_t start{0};
    size_t length{0};
    std::string input;

    Pep508Error(const std::string& msg, size_t s = 0, size_t l = 0,
                std::string input_str = {})
        : std::runtime_error(msg), start(s), length(l),
          input(std::move(input_str)) {}
};

// ============================================================================
// Cursor (character-level parser helper)
// ============================================================================

namespace detail {

/// Character-level cursor for parsing PEP 508 requirements.
class Cursor {
public:
    explicit Cursor(std::string_view input) : input_(input) {}

    size_t pos() const { return pos_; }
    bool is_done() const { return pos_ >= input_.size(); }

    std::optional<std::pair<size_t, char>> peek() const;
    std::optional<char> peek_char() const;
    std::optional<std::pair<size_t, char>> next();

    /// Consume while predicate holds, return (start, length).
    std::pair<size_t, size_t> take_while(std::function<bool(char)> predicate);

    /// Advance cursor by one character.
    Cursor& operator++() { if (pos_ < input_.size()) ++pos_; return *this; }
    Cursor operator++(int) { auto tmp = *this; ++(*this); return tmp; }

    /// Eat whitespace.
    void eat_whitespace();

    /// Try to eat a specific char, return position or nullopt.
    std::optional<size_t> eat_char(char c);

    /// Returns a slice of the input.
    std::string_view slice(size_t start, size_t len) const {
        return input_.substr(start, std::min(len, input_.size() - start));
    }

    /// Returns the full input string.
    std::string_view to_string() const { return input_; }

private:
    std::string_view input_;
    size_t pos_{0};
};

} // namespace detail

// ============================================================================
// Parser functions (exposed for testing)
// ============================================================================

namespace marker_parse {

/// Parse a marker key-op-value expression.
std::optional<MarkerExpression> parse_marker_key_op_value(
    detail::Cursor& cursor,
    std::function<void(std::string, std::string)> reporter);

/// Parse a full marker string (AND/OR/parens).
MarkerTree parse_markers(std::string_view input,
                         std::function<void(std::string, std::string)> reporter);

} // namespace marker_parse

} // namespace yv
