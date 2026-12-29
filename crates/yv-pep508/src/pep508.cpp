#include "yv/pep508.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include <stdexcept>
#if !defined(_WIN32)
#include <sys/utsname.h>
#endif

namespace yv {

namespace {

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

std::string_view trim_ascii(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

} // namespace

// ============================================================
// MarkerValue
// ============================================================

std::optional<MarkerValue> MarkerValue::from_keyword(std::string_view s) {
    if (s == "implementation_version") return MarkerValue{MarkerValueVersion::ImplementationVersion};
    if (s == "python_full_version") return MarkerValue{MarkerValueVersion::PythonFullVersion};
    if (s == "python_version") return MarkerValue{MarkerValueVersion::PythonVersion};

    if (s == "implementation_name") return MarkerValue{MarkerValueString::ImplementationName};
    if (s == "os_name" || s == "os.name") return MarkerValue{MarkerValueString::OsName};
    if (s == "platform_machine" || s == "platform.machine")
        return MarkerValue{MarkerValueString::PlatformMachine};
    if (s == "platform_python_implementation" || s == "platform.python_implementation" ||
        s == "python_implementation")
        return MarkerValue{MarkerValueString::PlatformPythonImplementation};
    if (s == "platform_release" || s == "platform.release")
        return MarkerValue{MarkerValueString::PlatformRelease};
    if (s == "platform_system" || s == "platform.system")
        return MarkerValue{MarkerValueString::PlatformSystem};
    if (s == "platform_version" || s == "platform.version")
        return MarkerValue{MarkerValueString::PlatformVersion};
    if (s == "sys_platform" || s == "sys.platform")
        return MarkerValue{MarkerValueString::SysPlatform};

    if (s == "extras") return MarkerValue{MarkerValueList::Extras};
    if (s == "dependency_groups") return MarkerValue{MarkerValueList::DependencyGroups};
    if (s == "extra") return MarkerValue{std::monostate{}};

    return std::nullopt;
}

std::string MarkerValue::to_string() const {
    if (is_env_version()) return std::string(marker_version_str(as_env_version()));
    if (is_env_string()) return std::string(marker_string_normalized(as_env_string()));
    if (is_env_list()) return std::string(marker_list_str(as_env_list()));
    if (is_extra()) return "extra";
    if (is_quoted_string()) return "'" + as_quoted_string() + "'";
    return "?";
}

// ============================================================
// MarkerOperator
// ============================================================

std::optional<MarkerOperator> parse_marker_operator(std::string_view s) {
    if (s == "==") return MarkerOperator::Equal;
    if (s == "!=") return MarkerOperator::NotEqual;
    if (s == ">")  return MarkerOperator::GreaterThan;
    if (s == ">=") return MarkerOperator::GreaterEqual;
    if (s == "<")  return MarkerOperator::LessThan;
    if (s == "<=") return MarkerOperator::LessEqual;
    if (s == "~=") return MarkerOperator::TildeEqual;
    if (s == "in") return MarkerOperator::In;
    if (s == "notin" || s == "not in") return MarkerOperator::NotIn;
    if (s == "contains") return MarkerOperator::Contains;
    if (s == "notcontains" || s == "not contains") return MarkerOperator::NotContains;
    return std::nullopt;
}

std::string_view marker_operator_str(MarkerOperator op) {
    switch (op) {
        case MarkerOperator::Equal: return "==";
        case MarkerOperator::GreaterThan: return ">";
        case MarkerOperator::GreaterEqual: return ">=";
        case MarkerOperator::LessThan: return "<";
        case MarkerOperator::LessEqual: return "<=";
        case MarkerOperator::TildeEqual: return "~=";
        case MarkerOperator::NotEqual: return "!=";
        case MarkerOperator::In: return "in";
        case MarkerOperator::NotIn: return "not in";
        case MarkerOperator::Contains: return "contains";
        case MarkerOperator::NotContains: return "not contains";
    }
    return "?";
}

MarkerOperator invert_marker_operator(MarkerOperator op) {
    switch (op) {
        case MarkerOperator::GreaterThan: return MarkerOperator::LessThan;
        case MarkerOperator::GreaterEqual: return MarkerOperator::LessEqual;
        case MarkerOperator::LessThan: return MarkerOperator::GreaterThan;
        case MarkerOperator::LessEqual: return MarkerOperator::GreaterEqual;
        case MarkerOperator::In: return MarkerOperator::Contains;
        case MarkerOperator::NotIn: return MarkerOperator::NotContains;
        case MarkerOperator::Contains: return MarkerOperator::In;
        case MarkerOperator::NotContains: return MarkerOperator::NotIn;
        default: return op;
    }
}

std::optional<MarkerOperator> negate_marker_operator(MarkerOperator op) {
    switch (op) {
        case MarkerOperator::Equal: return MarkerOperator::NotEqual;
        case MarkerOperator::NotEqual: return MarkerOperator::Equal;
        case MarkerOperator::GreaterThan: return MarkerOperator::LessEqual;
        case MarkerOperator::GreaterEqual: return MarkerOperator::LessThan;
        case MarkerOperator::LessThan: return MarkerOperator::GreaterEqual;
        case MarkerOperator::LessEqual: return MarkerOperator::GreaterThan;
        case MarkerOperator::In: return MarkerOperator::NotIn;
        case MarkerOperator::NotIn: return MarkerOperator::In;
        case MarkerOperator::Contains: return MarkerOperator::NotContains;
        case MarkerOperator::NotContains: return MarkerOperator::Contains;
        default: return std::nullopt;
    }
}

std::optional<Operator> marker_op_to_pep440(MarkerOperator op) {
    switch (op) {
        case MarkerOperator::Equal: return Operator::Equal;
        case MarkerOperator::NotEqual: return Operator::NotEqual;
        case MarkerOperator::GreaterThan: return Operator::GreaterThan;
        case MarkerOperator::GreaterEqual: return Operator::GreaterThanEqual;
        case MarkerOperator::LessThan: return Operator::LessThan;
        case MarkerOperator::LessEqual: return Operator::LessThanEqual;
        case MarkerOperator::TildeEqual: return Operator::TildeEqual;
        default: return std::nullopt;
    }
}

// ============================================================
// MarkerExpression::to_string
// ============================================================

std::string MarkerExpression::to_string() const {
    std::ostringstream oss;
    switch (kind) {
        case Kind::Version:
            oss << marker_version_str(version_key) << " "
                << operator_str(version_spec.get_operator()) << " '"
                << version_spec.get_version().to_string()
                << (operator_is_star(version_spec.get_operator()) ? ".*" : "") << "'";
            break;
        case Kind::VersionIn:
            oss << marker_version_str(version_key) << " "
                << (container_op == ContainerOperator::In ? "in" : "not in") << " '";
            for (size_t i = 0; i < version_list.size(); ++i) {
                if (i > 0) oss << ' ';
                oss << version_list[i].to_string();
            }
            oss << "'";
            break;
        case Kind::String:
            if (string_operator == MarkerOperator::Contains || string_operator == MarkerOperator::NotContains) {
                oss << "'" << string_value << "' "
                    << (string_operator == MarkerOperator::Contains ? "in" : "not in") << " "
                    << marker_string_normalized(string_key);
            } else {
                oss << marker_string_normalized(string_key) << " "
                    << marker_operator_str(string_operator) << " '"
                    << string_value << "'";
            }
            break;
        case Kind::Extra:
            oss << "extra " << (extra_operator == ExtraOperator::Equal ? "==" : "!=")
                << " '" << extra_name << "'";
            break;
        case Kind::List:
            oss << "'" << list_value << "' "
                << (list_operator == ContainerOperator::In ? "in" : "not in") << " "
                << marker_list_str(list_key);
            break;
    }
    return oss.str();
}

// ============================================================
// MarkerEnvironment
// ============================================================

const yv::Version& MarkerEnvironment::get_version(MarkerValueVersion key) const {
    switch (key) {
        case MarkerValueVersion::ImplementationVersion: return implementation_version;
        case MarkerValueVersion::PythonFullVersion: return python_full_version;
        case MarkerValueVersion::PythonVersion: return python_version;
    }
    throw std::runtime_error("Unknown version key");
}

std::string_view MarkerEnvironment::get_string(MarkerValueString key) const {
    switch (key) {
        case MarkerValueString::ImplementationName:
            return implementation_name;
        case MarkerValueString::PlatformPythonImplementation:
        case MarkerValueString::PlatformPythonImplementationDeprecated:
        case MarkerValueString::PythonImplementationDeprecated:
            return platform_python_implementation.empty()
                ? std::string_view(implementation_name)
                : std::string_view(platform_python_implementation);
        case MarkerValueString::OsName:
        case MarkerValueString::OsNameDeprecated:
            return os_name;
        case MarkerValueString::PlatformMachine:
        case MarkerValueString::PlatformMachineDeprecated:
            return platform_machine;
        case MarkerValueString::PlatformRelease: return platform_release;
        case MarkerValueString::PlatformSystem: return platform_system;
        case MarkerValueString::PlatformVersion:
        case MarkerValueString::PlatformVersionDeprecated:
            return platform_version;
        case MarkerValueString::SysPlatform:
        case MarkerValueString::SysPlatformDeprecated:
            return sys_platform;
    }
    return "";
}

MarkerEnvironment MarkerEnvironment::current() {
    MarkerEnvironment env;
    env.implementation_name = "cpython";
    env.platform_python_implementation = "CPython";
    env.python_version = Version::parse("3.12");
    env.python_full_version = Version::parse("3.12.0");
    env.implementation_version = env.python_full_version;
#if defined(_WIN32)
    env.os_name = "nt";
    env.sys_platform = "win32";
    env.platform_system = "Windows";
    env.platform_machine = "AMD64";
#elif defined(__APPLE__)
    env.os_name = "posix";
    env.sys_platform = "darwin";
    env.platform_system = "Darwin";
#if defined(__aarch64__)
    env.platform_machine = "arm64";
#else
    env.platform_machine = "x86_64";
#endif
#else
    env.os_name = "posix";
    env.sys_platform = "linux";
    env.platform_system = "Linux";
    struct utsname u{};
    if (::uname(&u) == 0) {
        env.platform_machine = u.machine;
        env.platform_release = u.release;
        env.platform_version = u.version;
    } else {
        env.platform_machine = "x86_64";
    }
#endif
    return env;
}

std::optional<MarkerEnvironment> MarkerEnvironmentBuilder::build() const {
    MarkerEnvironment env;
    env.implementation_name = implementation_name;
    env.os_name = os_name;
    env.platform_machine = platform_machine;
    env.platform_python_implementation = platform_python_implementation;
    env.platform_release = platform_release;
    env.platform_system = platform_system;
    env.platform_version = platform_version;
    env.sys_platform = sys_platform;

    try {
        env.implementation_version = !implementation_version.empty()
            ? yv::Version::parse(implementation_version) : yv::Version::parse("0");
        env.python_full_version = !python_full_version.empty()
            ? yv::Version::parse(python_full_version) : yv::Version::parse("0");
        env.python_version = !python_version.empty()
            ? yv::Version::parse(python_version) : yv::Version::parse("0");
    } catch (const std::exception&) {
        return std::nullopt;
    }
    return env;
}

// ============================================================
// Cursor
// ============================================================

namespace detail {

std::optional<std::pair<size_t, char>> Cursor::peek() const {
    if (is_done()) return std::nullopt;
    return std::make_pair(pos_, input_[pos_]);
}

std::optional<char> Cursor::peek_char() const {
    if (is_done()) return std::nullopt;
    return input_[pos_];
}

std::optional<std::pair<size_t, char>> Cursor::next() {
    auto result = peek();
    if (result) ++pos_;
    return result;
}

std::pair<size_t, size_t> Cursor::take_while(std::function<bool(char)> pred) {
    size_t start = pos_;
    while (!is_done() && pred(input_[pos_])) ++pos_;
    return {start, pos_ - start};
}

void Cursor::eat_whitespace() {
    while (!is_done() && std::isspace(static_cast<unsigned char>(input_[pos_]))) ++pos_;
}

std::optional<size_t> Cursor::eat_char(char c) {
    if (!is_done() && input_[pos_] == c) {
        ++pos_;
        return pos_ - 1;
    }
    return std::nullopt;
}

} // namespace detail

// ============================================================
// VerbatimUrl & Requirement
// ============================================================

VerbatimUrl VerbatimUrl::parse(std::string_view s) {
    auto t = trim_ascii(s);
    return VerbatimUrl{std::string(t), std::string(t)};
}

namespace {

std::optional<std::string> parse_name(detail::Cursor& c) {
    c.eat_whitespace();
    if (c.is_done()) return std::nullopt;
    char first = c.peek_char().value();
    // Поддерживаем также устаревшие имена пакетов, начинающиеся с `_` (как в апстриме uv-pep508).
    if (!std::isalnum(static_cast<unsigned char>(first)) && first != '_') return std::nullopt;

    size_t start = c.pos();
    ++c;
    while (!c.is_done()) {
        char ch = c.peek_char().value();
        if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '.' || ch == '_' || ch == '-') ++c;
        else break;
    }
    auto slice = c.slice(start, c.pos() - start);
    return std::string(slice);
}

std::vector<std::string> parse_extras(detail::Cursor& c) {
    std::vector<std::string> extras;
    c.eat_whitespace();
    size_t open_pos = c.pos();
    if (!c.eat_char('[')) return extras;
    bool closed = false;
    while (!c.is_done()) {
        c.eat_whitespace();
        if (c.eat_char(']')) {
            closed = true;
            break;
        }
        auto name = parse_name(c);
        if (!name) {
            throw Pep508Error("Expected extra name inside '[...]'", c.pos(), 1, "");
        }
        extras.push_back(*name);
        c.eat_whitespace();
        if (c.eat_char(']')) {
            closed = true;
            break;
        }
        if (!c.eat_char(',')) {
            throw Pep508Error("Expected ',' or ']' in extras list", c.pos(), 1, "");
        }
    }
    if (!closed) {
        throw Pep508Error("Expected ']' to close extras list", open_pos, 1, "");
    }
    return extras;
}

} // namespace

Requirement Requirement::parse(std::string_view input) {
    detail::Cursor c(input);
    auto name = parse_name(c);
    if (!name) throw Pep508Error("Expected package name", 0, input.size(), std::string(input));

    auto extras = parse_extras(c);
    c.eat_whitespace();

    std::optional<VersionSpecifiers> version;
    std::optional<std::string> url;

    if (!c.is_done() && c.peek_char() == '@') {
        ++c;
        c.eat_whitespace();
        size_t ustart = c.pos();
        while (!c.is_done() && c.peek_char() != ';') ++c;
        auto raw_url = trim_ascii(c.slice(ustart, c.pos() - ustart));
        if (raw_url.empty()) {
            throw Pep508Error("Expected URL after '@'", ustart, 1, std::string(input));
        }
        url = std::string(raw_url);
    } else if (!c.is_done() && c.peek_char() != ';') {
        // Поддержка необязательных круглых скобок вокруг спецификаторов версий: foo (>=1.0,<2.0)
        bool parens = c.eat_char('(').has_value();
        size_t vstart = c.pos();
        while (!c.is_done()) {
            char ch = *c.peek_char();
            if (parens && ch == ')') break;
            if (!parens && ch == ';') break;
            ++c;
        }
        auto spec_str = trim_ascii(c.slice(vstart, c.pos() - vstart));
        if (parens) c.eat_char(')');
        if (!spec_str.empty()) {
            version = VersionSpecifiers::parse(spec_str);
        }
    }

    MarkerTree marker = MarkerTree::always_true();
    c.eat_whitespace();
    if (c.eat_char(';')) {
        c.eat_whitespace();
        if (!c.is_done()) {
            auto marker_str = trim_ascii(c.slice(c.pos(), input.size() - c.pos()));
            if (!marker_str.empty()) {
                marker = MarkerTree::parse(marker_str);
            }
        }
    }

    return Requirement{*name, std::move(extras), std::move(version), marker, std::move(url)};
}

std::string Requirement::to_string() const {
    std::ostringstream oss;
    oss << name;
    if (!extras.empty()) {
        oss << '[';
        for (size_t i = 0; i < extras.size(); ++i) {
            if (i > 0) oss << ',';
            oss << extras[i];
        }
        oss << ']';
    }
    if (url) {
        oss << " @ " << *url;
    } else if (version_spec && !version_spec->is_empty()) {
        oss << version_spec->to_string();
    }
    auto ms = marker.try_to_string();
    if (ms && *ms != "always") {
        oss << " ; " << *ms;
    }
    return oss.str();
}

// ============================================================
// Рекурсивный спуск для разбора маркеров PEP 508
// ============================================================

namespace marker_parse {

namespace {

enum class TokKind : uint8_t {
    End, LParen, RParen, And, Or, String, Ident, Op
};

struct Tok {
    TokKind kind{TokKind::End};
    std::string text;
    size_t pos{0};
};

std::vector<Tok> tokenize_markers(std::string_view input) {
    std::vector<Tok> toks;
    size_t i = 0;
    const size_t n = input.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(input[i]))) ++i;
        if (i >= n) break;
        size_t start = i;
        char c = input[i];

        if (c == '(') { toks.push_back({TokKind::LParen, "(", start}); ++i; continue; }
        if (c == ')') { toks.push_back({TokKind::RParen, ")", start}); ++i; continue; }

        if (c == '\'' || c == '"') {
            char q = c;
            ++i;
            std::string val;
            while (i < n && input[i] != q) {
                if (input[i] == '\\' && i + 1 < n) { ++i; val.push_back(input[i++]); }
                else val.push_back(input[i++]);
            }
            if (i < n && input[i] == q) ++i;
            toks.push_back({TokKind::String, std::move(val), start});
            continue;
        }

        // Операторы сравнения без обязательных пробелов: ===, ==, !=, <=, >=, ~=, <, >
        if (c == '=' || c == '!' || c == '<' || c == '>' || c == '~') {
            std::string op;
            op.push_back(c);
            ++i;
            if (i < n && input[i] == '=') {
                op.push_back('=');
                ++i;
                if (op == "==" && i < n && input[i] == '=') { op.push_back('='); ++i; }
            }
            toks.push_back({TokKind::Op, std::move(op), start});
            continue;
        }

        // Идентификатор / ключевое слово (a-zA-Z0-9_.)
        std::string word;
        while (i < n) {
            char ch = input[i];
            if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '.') {
                word.push_back(ch);
                ++i;
            } else {
                break;
            }
        }
        if (word.empty()) { ++i; continue; }

        std::string low = to_lower_ascii(word);
        if (low == "and") toks.push_back({TokKind::And, word, start});
        else if (low == "or") toks.push_back({TokKind::Or, word, start});
        else if (low == "in") toks.push_back({TokKind::Op, "in", start});
        else if (low == "not") {
            // Проверка на двухсловный оператор "not in"
            size_t j = i;
            while (j < n && std::isspace(static_cast<unsigned char>(input[j]))) ++j;
            if (j + 2 <= n && to_lower_ascii(input.substr(j, 2)) == "in" &&
                (j + 2 == n || !std::isalnum(static_cast<unsigned char>(input[j + 2])))) {
                i = j + 2;
                toks.push_back({TokKind::Op, "not in", start});
            } else {
                toks.push_back({TokKind::Op, "not", start});
            }
        } else {
            toks.push_back({TokKind::Ident, std::move(word), start});
        }
    }
    toks.push_back({TokKind::End, "", n});
    return toks;
}

class MarkerParser {
public:
    MarkerParser(std::vector<Tok> toks, std::function<void(std::string, std::string)> reporter)
        : toks_(std::move(toks)), reporter_(std::move(reporter)) {}

    MarkerTree parse_or() {
        MarkerTree lhs = parse_and();
        while (peek().kind == TokKind::Or) {
            consume();
            MarkerTree rhs = parse_and();
            lhs.or_with(rhs);
        }
        return lhs;
    }

    MarkerTree parse_and() {
        MarkerTree lhs = parse_primary();
        while (peek().kind == TokKind::And) {
            consume();
            MarkerTree rhs = parse_primary();
            lhs.and_with(rhs);
        }
        return lhs;
    }

    MarkerTree parse_primary() {
        if (peek().kind == TokKind::LParen) {
            consume();
            MarkerTree inner = parse_or();
            if (peek().kind == TokKind::RParen) consume();
            return inner;
        }
        auto expr = parse_comparison();
        if (expr) return MarkerTree::expression(*expr);
        return MarkerTree::always_true();
    }

    std::optional<MarkerExpression> parse_comparison() {
        if (peek().kind != TokKind::Ident && peek().kind != TokKind::String) return std::nullopt;
        Tok lhs = consume();
        if (peek().kind != TokKind::Op) return std::nullopt;
        Tok op_tok = consume();
        if (peek().kind != TokKind::Ident && peek().kind != TokKind::String) return std::nullopt;
        Tok rhs = consume();

        auto mop = parse_marker_operator(op_tok.text);
        if (!mop) return std::nullopt;

        // Определяем, какая сторона является ключом окружения, а какая — строковым литералом
        bool lhs_is_str = (lhs.kind == TokKind::String);
        bool rhs_is_str = (rhs.kind == TokKind::String);

        if (lhs_is_str && !rhs_is_str) {
            // Инвертированное выражение вида `'linux' in sys_platform` или `'3.8' < python_version`
            auto mv = MarkerValue::from_keyword(rhs.text);
            if (!mv) return std::nullopt;
            if (mv->is_extra()) {
                auto eop = (*mop == MarkerOperator::NotEqual) ? ExtraOperator::NotEqual : ExtraOperator::Equal;
                return MarkerExpression::make_extra(lhs.text, eop);
            }
            if (mv->is_env_list()) {
                ContainerOperator cop = (*mop == MarkerOperator::NotIn)
                    ? ContainerOperator::NotIn : ContainerOperator::In;
                MarkerExpression e;
                e.kind = MarkerExpression::Kind::List;
                e.list_key = mv->as_env_list();
                e.list_value = lhs.text;
                e.list_operator = cop;
                return e;
            }
            MarkerOperator inv = invert_marker_operator(*mop);
            if (mv->is_env_version()) {
                auto p440 = marker_op_to_pep440(inv);
                if (!p440) return std::nullopt;
                auto spec = VersionSpecifier::parse(std::string(operator_str(*p440)) + lhs.text);
                return MarkerExpression::make_version(mv->as_env_version(), std::move(spec));
            }
            if (mv->is_env_string()) {
                return MarkerExpression::make_string(mv->as_env_string(), inv, lhs.text);
            }
            return std::nullopt;
        }

        if (!lhs_is_str && rhs_is_str) {
            auto mv = MarkerValue::from_keyword(lhs.text);
            if (!mv) {
                if (reporter_) reporter_("Unknown marker", lhs.text);
                return std::nullopt;
            }
            if (mv->is_extra()) {
                auto eop = (*mop == MarkerOperator::NotEqual) ? ExtraOperator::NotEqual : ExtraOperator::Equal;
                return MarkerExpression::make_extra(rhs.text, eop);
            }
            if (mv->is_env_list()) {
                ContainerOperator cop = (*mop == MarkerOperator::NotIn)
                    ? ContainerOperator::NotIn : ContainerOperator::In;
                MarkerExpression e;
                e.kind = MarkerExpression::Kind::List;
                e.list_key = mv->as_env_list();
                e.list_value = rhs.text;
                e.list_operator = cop;
                return e;
            }
            if (mv->is_env_version()) {
                auto p440 = marker_op_to_pep440(*mop);
                if (!p440) return std::nullopt;
                auto spec = VersionSpecifier::parse(std::string(operator_str(*p440)) + rhs.text);
                return MarkerExpression::make_version(mv->as_env_version(), std::move(spec));
            }
            if (mv->is_env_string()) {
                return MarkerExpression::make_string(mv->as_env_string(), *mop, rhs.text);
            }
        }
        return std::nullopt;
    }

private:
    const Tok& peek() const { return toks_[idx_]; }
    Tok consume() {
        Tok t = toks_[idx_];
        if (idx_ + 1 < toks_.size()) ++idx_;
        return t;
    }

    std::vector<Tok> toks_;
    size_t idx_{0};
    std::function<void(std::string, std::string)> reporter_;
};

} // namespace

std::optional<MarkerExpression> parse_marker_key_op_value(
    detail::Cursor& cursor,
    std::function<void(std::string, std::string)> reporter) {
    auto toks = tokenize_markers(cursor.to_string().substr(cursor.pos()));
    MarkerParser parser(std::move(toks), std::move(reporter));
    return parser.parse_comparison();
}

MarkerTree parse_markers(std::string_view input,
                         std::function<void(std::string, std::string)> reporter) {
    auto trimmed = trim_ascii(input);
    if (trimmed.empty()) return MarkerTree::always_true();
    auto toks = tokenize_markers(trimmed);
    MarkerParser parser(std::move(toks), std::move(reporter));
    return parser.parse_or();
}

} // namespace marker_parse

} // namespace yv
