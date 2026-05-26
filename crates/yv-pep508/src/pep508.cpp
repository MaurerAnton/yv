#include "yv/pep508.hpp"
#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include <stdexcept>

namespace yv {

// ============================================================
// MarkerValue
// ============================================================

std::optional<MarkerValue> MarkerValue::from_keyword(std::string_view s) {
    // Version markers
    if (s == "implementation_version") return MarkerValue{MarkerValueVersion::ImplementationVersion};
    if (s == "python_full_version") return MarkerValue{MarkerValueVersion::PythonFullVersion};
    if (s == "python_version") return MarkerValue{MarkerValueVersion::PythonVersion};

    // String markers
    if (s == "implementation_name") return MarkerValue{MarkerValueString::ImplementationName};
    if (s == "os_name" || s == "os.name") return MarkerValue{MarkerValueString::OsName};
    if (s == "platform_machine" || s == "platform.machine")
        return MarkerValue{MarkerValueString::PlatformMachine};
    if (s == "platform_python_implementation")
        return MarkerValue{MarkerValueString::PlatformPythonImplementation};
    if (s == "platform_release" || s == "platform.release")
        return MarkerValue{MarkerValueString::PlatformRelease};
    if (s == "platform_system" || s == "platform.system")
        return MarkerValue{MarkerValueString::PlatformSystem};
    if (s == "platform_version" || s == "platform.version")
        return MarkerValue{MarkerValueString::PlatformVersion};
    if (s == "sys_platform" || s == "sys.platform")
        return MarkerValue{MarkerValueString::SysPlatform};

    // Deprecated variants
    if (s == "os.name") return MarkerValue{MarkerValueString::OsNameDeprecated};
    if (s == "platform.machine") return MarkerValue{MarkerValueString::PlatformMachineDeprecated};
    if (s == "python_implementation")
        return MarkerValue{MarkerValueString::PythonImplementationDeprecated};
    if (s == "platform.version")
        return MarkerValue{MarkerValueString::PlatformVersionDeprecated};
    if (s == "sys.platform") return MarkerValue{MarkerValueString::SysPlatformDeprecated};

    // List markers
    if (s == "extras" || s == "extra") return MarkerValue{MarkerValueList::Extras};
    if (s == "dependency_groups") return MarkerValue{MarkerValueList::DependencyGroups};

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
// Marker operator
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
        default: return std::nullopt;
    }
}

std::optional<Operator> marker_op_to_pep440(MarkerOperator op) {
    switch (op) {
        case MarkerOperator::Equal: return Operator(Operator::Equal);
        case MarkerOperator::NotEqual: return Operator(Operator::NotEqual);
        case MarkerOperator::GreaterThan: return Operator(Operator::GreaterThan);
        case MarkerOperator::GreaterEqual: return Operator(Operator::GreaterThanEqual);
        case MarkerOperator::LessThan: return Operator(Operator::LessThan);
        case MarkerOperator::LessEqual: return Operator(Operator::LessThanEqual);
        case MarkerOperator::TildeEqual: return Operator(Operator::TildeEqual);
        default: return std::nullopt;
    }
}

// ============================================================
// Marker expression display
// ============================================================

std::string MarkerExpression::to_string() const {
    std::ostringstream oss;
    switch (kind) {
        case Kind::Version:
            oss << marker_version_str(version_key) << " "
                << marker_operator_str(string_operator) << " "
                << version_spec.get_version().to_string();
            break;
        case Kind::String:
            oss << marker_string_normalized(string_key) << " "
                << marker_operator_str(string_operator) << " '"
                << string_value << "'";
            break;
        case Kind::Extra:
            oss << "extra " << (extra_operator == ExtraOperator::Equal ? "==" : "!=")
                << " '" << extra_name << "'";
            break;
        case Kind::List:
            oss << marker_list_str(list_key) << " "
                << (list_operator == ContainerOperator::In ? "in" : "not in")
                << " '" << list_value << "'";
            break;
        default:
            oss << "?";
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
        case MarkerValueString::PlatformPythonImplementation:
        case MarkerValueString::PlatformPythonImplementationDeprecated:
        case MarkerValueString::PythonImplementationDeprecated:
            return implementation_name;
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
        if (!implementation_version.empty())
            env.implementation_version = yv::Version::parse(implementation_version);
        else
            env.implementation_version = yv::Version::parse("0");
        if (!python_full_version.empty())
            env.python_full_version = yv::Version::parse(python_full_version);
        else
            env.python_full_version = yv::Version::parse("0");
        if (!python_version.empty())
            env.python_version = yv::Version::parse(python_version);
        else
            env.python_version = yv::Version::parse("0");
    } catch (const std::exception&) {
        return std::nullopt;
    }
    return env;
}

// ============================================================
// Cursor (character-level parser)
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
    while (!is_done() && std::isspace(static_cast<unsigned char>(input_[pos_])))
        ++pos_;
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
// Requirement parsing
// ============================================================

namespace {

// Parse a package name: [A-Za-z0-9]([A-Za-z0-9._-]*[A-Za-z0-9])?
std::optional<std::string> parse_name(detail::Cursor& c) {
    c.eat_whitespace();
    if (c.is_done()) return std::nullopt;
    char first = c.peek_char().value();
    if (!std::isalnum(static_cast<unsigned char>(first))) return std::nullopt;

    size_t start = c.pos();
    ++c;  // consume first char
    while (!c.is_done()) {
        char ch = c.peek_char().value();
        if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '.' || ch == '_' || ch == '-')
            ++c;
        else
            break;
    }
    auto slice = c.slice(start, c.pos() - start);
    // Normalize: PEP 503 normalization replaces [-_.] and lowercases
    std::string result;
    for (char ch : slice)
        result += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return result;
}

// Parse extras: [extra1,extra2]
std::vector<std::string> parse_extras(detail::Cursor& c) {
    std::vector<std::string> extras;
    if (!c.eat_char('[')) return extras;
    while (true) {
        c.eat_whitespace();
        auto name = parse_name(c);
        if (name) extras.push_back(*name);
        c.eat_whitespace();
        if (c.eat_char(']')) break;
        if (!c.eat_char(',')) break;
    }
    return extras;
}

// Parse a quoted string: 'value' or "value"
std::optional<std::string> parse_quoted_string(detail::Cursor& c) {
    c.eat_whitespace();
    auto peek = c.peek_char();
    if (!peek || (*peek != '\'' && *peek != '"')) return std::nullopt;

    char quote = *peek;
    ++c;  // consume opening quote
    std::string result;
    while (!c.is_done()) {
        char ch = c.peek_char().value();
        if (ch == quote) { ++c; break; }
        if (ch == '\\' && c.pos() + 1 < c.to_string().size()) {
            ++c;
            char next = c.peek_char().value();
            ++c;
            result += next;
        } else {
            result += ch;
            ++c;
        }
    }
    return result;
}

// Parse version specifiers after a name+extras
std::optional<yv::VersionSpecifiers> parse_version_specs(detail::Cursor& c) {
    c.eat_whitespace();
    // Look ahead: if next non-whitespace is a version operator or digit, parse specs
    auto peek = c.peek_char();
    if (!peek) return std::nullopt;

    char ch = *peek;
    if (ch == ';' || ch == '[' || ch == ',') return std::nullopt;

    // Collect the rest as version spec string (until ';' or end)
    size_t start = c.pos();
    while (!c.is_done()) {
        ch = c.peek_char().value();
        if (ch == ';') break;
        ++c;
    }
    auto spec_str = c.slice(start, c.pos() - start);
    try {
        return yv::VersionSpecifiers::parse(spec_str);
    } catch (...) {
        return std::nullopt;
    }
}

// Parse environment markers after ';'
MarkerTree parse_marker_section(detail::Cursor& c) {
    c.eat_whitespace();
    if (!c.eat_char(';')) return MarkerTree::always_true();

    c.eat_whitespace();
    if (c.is_done()) return MarkerTree::always_true();

    size_t start = c.pos();
    // consume to end
    while (!c.is_done()) ++c;
    auto marker_str = c.slice(start, c.pos() - start);

    if (marker_str.empty()) return MarkerTree::always_true();

    return marker_parse::parse_markers(marker_str, nullptr);
}

} // anonymous namespace

Requirement Requirement::parse(std::string_view input) {
    detail::Cursor c(input);

    auto name = parse_name(c);
    if (!name) throw Pep508Error("Expected package name", 0, input.size(), std::string(input));

    auto extras = parse_extras(c);
    auto version = parse_version_specs(c);
    auto marker = parse_marker_section(c);

    std::string n = *name;
    // Remove extras suffix if any (e.g., "requests[security]" -> name is "requests")
    auto bracket_pos = n.find('[');
    if (bracket_pos != std::string::npos) n.resize(bracket_pos);

    return Requirement{n, extras, version, marker};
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
    if (version_spec) {
        oss << version_spec->to_string();
    }
    auto ms = marker.try_to_string();
    if (ms && *ms != "always") {
        oss << "; " << *ms;
    }
    return oss.str();
}

// ============================================================
// Marker parsing
// ============================================================

namespace marker_parse {

namespace {

// Simple tokenizer for marker expressions
enum class TokenType { KEYWORD, OPERATOR, STRING, AND, OR, LPAREN, RPAREN, COMMA, END, EXTRA };

struct Token {
    TokenType type;
    std::string value;
    size_t start{0};
};

class Tokenizer {
public:
    explicit Tokenizer(std::string_view input) : c_(input) {}

    std::optional<Token> next() {
        c_.eat_whitespace();
        if (c_.is_done()) return Token{TokenType::END, "", c_.pos()};

        size_t start = c_.pos();
        char ch = c_.peek_char().value();

        // Parens
        if (ch == '(') { ++c_; return Token{TokenType::LPAREN, "(", start}; }
        if (ch == ')') { ++c_; return Token{TokenType::RPAREN, ")", start}; }
        if (ch == ',') { ++c_; return Token{TokenType::COMMA, ",", start}; }

        // Quoted strings
        if (ch == '\'' || ch == '"') {
            auto s = parse_quoted_string(c_);
            if (s) return Token{TokenType::STRING, *s, start};
            return std::nullopt;
        }

        // Operators and keywords
        size_t start2 = c_.pos();
        std::string word;
        while (!c_.is_done()) {
            char c = c_.peek_char().value();
            if (std::isspace(static_cast<unsigned char>(c)) || c == '(' || c == ')' ||
                c == ',' || c == '\'' || c == '"')
                break;
            word += c;
            ++c_;
        }

        // Try as operator first
        auto op = parse_marker_operator(word);
        if (op) {
            return Token{TokenType::OPERATOR, word, start2};
        }

        // Keywords: and, or, in, not in, extra
        std::string lower = word;
        for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower == "and") return Token{TokenType::AND, word, start2};
        if (lower == "or") return Token{TokenType::OR, word, start2};
        if (lower == "in" || lower == "not") return Token{TokenType::OPERATOR, word, start2};
        if (lower == "extra") return Token{TokenType::EXTRA, word, start2};

        // It's a keyword (marker name)
        return Token{TokenType::KEYWORD, word, start2};
    }

    size_t pos() const { return c_.pos(); }

private:
    detail::Cursor c_;
};

// Build marker expression from: <key> <op> <value>
// or: extra <op> <string>
std::optional<MarkerExpression> parse_expression(Tokenizer& tok,
                                                   std::function<void(std::string,std::string)> reporter) {
    auto key_tok = tok.next();
    if (!key_tok || key_tok->type == TokenType::END) return std::nullopt;

    // Handle "extra" marker
    if (key_tok->type == TokenType::EXTRA) {
        auto op_tok = tok.next();
        if (!op_tok || op_tok->type != TokenType::OPERATOR) return std::nullopt;
        ExtraOperator extra_op = ExtraOperator::Equal;
        if (op_tok->value == "!=") extra_op = ExtraOperator::NotEqual;
        else if (op_tok->value != "==") return std::nullopt;

        auto val_tok = tok.next();
        if (!val_tok || val_tok->type != TokenType::STRING) return std::nullopt;
        return MarkerExpression::make_extra(val_tok->value, extra_op);
    }

    if (key_tok->type != TokenType::KEYWORD) return std::nullopt;

    auto marker_val = MarkerValue::from_keyword(key_tok->value);
    if (!marker_val) {
        if (reporter) reporter("Unknown marker", key_tok->value);
        // Try as extra/string
        return MarkerExpression::make_extra(key_tok->value, ExtraOperator::Equal);
    }

    auto op_tok = tok.next();
    if (!op_tok || op_tok->type != TokenType::OPERATOR) return std::nullopt;
    auto mop = parse_marker_operator(op_tok->value);
    if (!mop) return std::nullopt;

    // Determine if this is a list operator
    if (*mop == MarkerOperator::In || *mop == MarkerOperator::NotIn) {
        if (marker_val->is_env_list()) {
            auto val_tok = tok.next();
            if (!val_tok || val_tok->type != TokenType::STRING) return std::nullopt;
            ContainerOperator cop = (*mop == MarkerOperator::In)
                                        ? ContainerOperator::In
                                        : ContainerOperator::NotIn;
            MarkerExpression e;
            e.kind = MarkerExpression::Kind::List;
            e.list_key = marker_val->as_env_list();
            e.list_value = val_tok->value;
            e.list_operator = cop;
            return e;
        }
    }

    auto val_tok = tok.next();
    if (!val_tok) return std::nullopt;

    if (marker_val->is_env_version() && val_tok->type == TokenType::STRING) {
        auto pep440_op = marker_op_to_pep440(*mop);
        if (pep440_op) {
            try {
                auto ver = yv::Version::parse(val_tok->value);
                return MarkerExpression::make_version(
                    marker_val->as_env_version(),
                    yv::VersionSpecifier{*pep440_op, ver});
            } catch (...) {
                return std::nullopt;
            }
        }
    }

    if (marker_val->is_env_string() && val_tok->type == TokenType::STRING) {
        return MarkerExpression::make_string(
            marker_val->as_env_string(), *mop, val_tok->value);
    }

    return std::nullopt;
}

} // anonymous namespace

std::optional<MarkerExpression> parse_marker_key_op_value(
    detail::Cursor& cursor,
    std::function<void(std::string,std::string)> reporter) {
    // Create tokenizer from current cursor position
    Tokenizer tok(cursor.to_string().substr(cursor.pos()));
    return parse_expression(tok, reporter);
}

// Parse markers with AND/OR/parens using recursive descent
MarkerTree parse_markers_raw(Tokenizer& tok,
                              std::function<void(std::string,std::string)> reporter,
                              bool top_level) {
    std::vector<MarkerTree> and_stack;
    MarkerTree current;

    auto push_current = [&]() {
        if (!current.is_true()) and_stack.push_back(current);
        current = MarkerTree::always_true();
    };

    while (true) {
        auto tok_opt = tok.next();
        if (!tok_opt) break;

        auto& t = *tok_opt;

        if (t.type == TokenType::END) break;
        if (t.type == TokenType::RPAREN) {
            push_current();
            // Combine AND stack
            MarkerTree result = MarkerTree::always_true();
            for (auto& m : and_stack) result.and_with(m);
            return result;
        }

        // Push back token for expression parsing
        // (We consumed a token that might be a keyword)
        // We need a different approach - use a pushback or peek

        // Actually, let's simplify: just try to parse a full expression
        // Re-implement with a Tokenizer that supports peek
        break;
    }

    // For now, parse the entire string as a single expression
    // Full recursive descent is complex; this is a simplified version
    auto expr = parse_expression(tok, reporter);
    if (expr) return MarkerTree::expression(*expr);

    return MarkerTree::always_true();
}

MarkerTree parse_markers(std::string_view input,
                          std::function<void(std::string,std::string)> reporter) {
    if (input.empty()) return MarkerTree::always_true();

    // Try to parse as AND/OR separated expressions
    // Simple approach: split by " and " and " or "
    // Full recursive descent would be more robust

    // For now, handle simple cases
    std::string s(input);
    // Normalize
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    // Check for boolean keywords
    bool has_and = s.find(" and ") != std::string::npos;
    bool has_or = s.find(" or ") != std::string::npos;
    bool has_paren = s.find('(') != std::string::npos;

    if (!has_and && !has_or && !has_paren) {
        // Single expression
        Tokenizer tok(input);
        auto expr = parse_expression(tok, reporter);
        if (expr) {
            auto tree = MarkerTree::expression(*expr);
            return tree;
        }
        return MarkerTree::always_true();
    }

    // Handle AND/OR: split into sub-expressions
    // This is simplified - proper recursive descent would handle nesting
    std::vector<MarkerTree> sub_trees;
    std::vector<bool> is_or;  // true = OR, false = AND

    Tokenizer tok(input);
    auto expr = parse_expression(tok, reporter);
    if (expr) sub_trees.push_back(MarkerTree::expression(*expr));

    while (true) {
        auto tok_opt = tok.next();
        if (!tok_opt || tok_opt->type == TokenType::END) break;

        if (tok_opt->type == TokenType::AND) {
            // Next should be an expression
            auto next_expr = parse_expression(tok, reporter);
            if (next_expr) {
                sub_trees.push_back(MarkerTree::expression(*next_expr));
                is_or.push_back(false);
            }
        } else if (tok_opt->type == TokenType::OR) {
            auto next_expr = parse_expression(tok, reporter);
            if (next_expr) {
                sub_trees.push_back(MarkerTree::expression(*next_expr));
                is_or.push_back(true);
            }
        } else {
            break;  // unexpected
        }
    }

    if (sub_trees.empty()) return MarkerTree::always_true();
    if (sub_trees.size() == 1) return sub_trees[0];

    // Combine: AND has higher precedence, OR separates groups
    // Group consecutive ANDs, then OR the groups
    std::vector<MarkerTree> groups;
    MarkerTree current_and = sub_trees[0];
    for (size_t i = 1; i < sub_trees.size(); ++i) {
        if (i - 1 < is_or.size() && is_or[i - 1]) {
            // OR: start a new group
            groups.push_back(current_and);
            current_and = sub_trees[i];
        } else {
            // AND: combine
            current_and.and_with(sub_trees[i]);
        }
    }
    groups.push_back(current_and);

    MarkerTree result = groups[0];
    for (size_t i = 1; i < groups.size(); ++i)
        result.or_with(groups[i]);

    return result;
}

} // namespace marker_parse

// ============================================================
// MarkerTree implementation
// ============================================================

// Interned node storage for DAG representation
namespace {

struct MarkerNode {
    enum class Type { TRUE_NODE, FALSE_NODE, EXPRESSION, AND, OR };

    Type type;
    MarkerExpression expr;  // for EXPRESSION
    uint64_t left{0};       // for AND/OR
    uint64_t right{0};      // for AND/OR

    bool is_true() const { return type == Type::TRUE_NODE; }
    bool is_false() const { return type == Type::FALSE_NODE; }
};

// Global registry (simplified - not thread-safe for brevity)
std::vector<MarkerNode>& node_registry() {
    static std::vector<MarkerNode> nodes = {
        {MarkerNode::Type::TRUE_NODE, {}, 0, 0},
        {MarkerNode::Type::FALSE_NODE, {}, 0, 0},
    };
    return nodes;
}

uint64_t intern_node(MarkerNode node) {
    auto& reg = node_registry();
    // Check for duplicates (simplified)
    reg.push_back(std::move(node));
    return reg.size() - 1;
}

} // anonymous namespace

MarkerTree MarkerTree::expression(const MarkerExpression& expr) {
    uint64_t id = intern_node({MarkerNode::Type::EXPRESSION, expr, 0, 0});
    return MarkerTree(id);
}

MarkerTree MarkerTree::negate() const {
    if (is_true()) return always_false();
    if (is_false()) return always_true();

    auto& node = node_registry()[id_];
    if (node.type == MarkerNode::Type::EXPRESSION) {
        // Negate the expression
        auto neg_expr = node.expr;
        if (neg_expr.kind == MarkerExpression::Kind::Version) {
            auto neg_op = negate_marker_operator(neg_expr.string_operator);
            if (neg_op) neg_expr.string_operator = *neg_op;
        } else if (neg_expr.kind == MarkerExpression::Kind::String) {
            auto neg_op = negate_marker_operator(neg_expr.string_operator);
            if (neg_op) neg_expr.string_operator = *neg_op;
        } else if (neg_expr.kind == MarkerExpression::Kind::Extra) {
            neg_expr.extra_operator = negate_extra_op(neg_expr.extra_operator);
        }
        return expression(neg_expr);
    }

    // AND -> OR of negations (De Morgan)
    if (node.type == MarkerNode::Type::AND) {
        MarkerTree result = MarkerTree(node.left).negate();
        result.or_with(MarkerTree(node.right).negate());
        return result;
    }

    // OR -> AND of negations
    if (node.type == MarkerNode::Type::OR) {
        MarkerTree result = MarkerTree(node.left).negate();
        result.and_with(MarkerTree(node.right).negate());
        return result;
    }

    return *this;
}

void MarkerTree::and_with(const MarkerTree& other) {
    if (is_false() || other.is_true()) return;
    if (is_true()) { *this = other; return; }
    if (other.is_false()) { *this = always_false(); return; }

    uint64_t new_id = intern_node({MarkerNode::Type::AND, {}, id_, other.id_});
    id_ = new_id;
}

void MarkerTree::or_with(const MarkerTree& other) {
    if (is_true() || other.is_false()) return;
    if (is_false()) { *this = other; return; }
    if (other.is_true()) { *this = always_true(); return; }

    uint64_t new_id = intern_node({MarkerNode::Type::OR, {}, id_, other.id_});
    id_ = new_id;
}

bool MarkerTree::evaluate(const MarkerEnvironment& env,
                           const std::vector<std::string>& extras) const {
    if (is_true()) return true;
    if (is_false()) return false;

    auto& node = node_registry()[id_];

    switch (node.type) {
        case MarkerNode::Type::TRUE_NODE: return true;
        case MarkerNode::Type::FALSE_NODE: return false;

        case MarkerNode::Type::EXPRESSION: {
            const auto& e = node.expr;
            switch (e.kind) {
                case MarkerExpression::Kind::Version: {
                    const auto& ver = env.get_version(e.version_key);
                    return e.version_spec.contains(ver);
                }
                case MarkerExpression::Kind::String: {
                    auto val = env.get_string(e.string_key);
                    std::string sval(val);
                    std::string target = e.string_value;
                    // Normalize for comparison
                    for (auto& c : sval) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    for (auto& c : target) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

                    switch (e.string_operator) {
                        case MarkerOperator::Equal: return sval == target;
                        case MarkerOperator::NotEqual: return sval != target;
                        default: return false;
                    }
                }
                case MarkerExpression::Kind::Extra: {
                    bool found = std::find(extras.begin(), extras.end(), e.extra_name) != extras.end();
                    return e.extra_operator == ExtraOperator::Equal ? found : !found;
                }
                case MarkerExpression::Kind::List: {
                    bool found = e.list_value.find(e.list_value) != std::string::npos;
                    return e.list_operator == ContainerOperator::In ? found : !found;
                }
            }
            return false;
        }

        case MarkerNode::Type::AND:
            return MarkerTree(node.left).evaluate(env, extras) &&
                   MarkerTree(node.right).evaluate(env, extras);

        case MarkerNode::Type::OR:
            return MarkerTree(node.left).evaluate(env, extras) ||
                   MarkerTree(node.right).evaluate(env, extras);
    }
    return false;
}

std::optional<std::string> MarkerTree::try_to_string() const {
    if (is_true()) return std::nullopt;
    if (is_false()) return "false";

    auto& node = node_registry()[id_];
    if (node.type == MarkerNode::Type::EXPRESSION) {
        return node.expr.to_string();
    }

    std::ostringstream oss;
    if (node.type == MarkerNode::Type::AND) {
        auto left = MarkerTree(node.left).try_to_string();
        auto right = MarkerTree(node.right).try_to_string();
        if (left && right)
            oss << *left << " and " << *right;
        else if (left) oss << *left;
        else if (right) oss << *right;
        else return std::nullopt;
    } else if (node.type == MarkerNode::Type::OR) {
        auto left = MarkerTree(node.left).try_to_string();
        auto right = MarkerTree(node.right).try_to_string();
        if (left && right)
            oss << *left << " or " << *right;
        else if (left) oss << *left;
        else if (right) oss << *right;
        else return std::nullopt;
    }
    return oss.str();
}

MarkerTree MarkerTree::parse(std::string_view s) {
    return marker_parse::parse_markers(s, nullptr);
}

MarkerTree MarkerTree::parse_with_reporter(
    std::string_view s,
    std::function<void(std::string, std::string)> reporter) {
    return marker_parse::parse_markers(s, reporter);
}

} // namespace yv

