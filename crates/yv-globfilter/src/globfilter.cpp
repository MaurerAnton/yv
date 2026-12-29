#include "yv/globfilter.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>
#include <utility>

namespace yv::globfilter {

// ============================================================
// Внутреннее представление скомпилированного глоба (NFA / DP)
// ============================================================

struct PortableGlob::Impl {
    enum class TokenKind {
        Literal,        // точный символ
        AnyOne,         // '?' — один символ кроме '/'
        AnySeq,         // '*' — любая последовательность кроме '/'
        AnyRecursive,   // '**' — любая последовательность включая '/'
        CharClass,      // [...] — диапазон / набор символов
    };

    struct CharRange {
        unsigned char lo{0};
        unsigned char hi{0};
    };

    struct Token {
        TokenKind kind{TokenKind::Literal};
        char literal{0};
        bool negated{false};
        std::vector<CharRange> ranges;
    };

    /// Узел AST для поддержки {a,b} чередования и вложенных комбинаций.
    struct Node {
        enum class Kind {
            Sequence,
            Alternation,
            Literal,
            AnyOne,
            AnySeq,
            AnyRecursive,
            CharClass,
        };
        Kind kind{Kind::Sequence};
        char literal{0};
        bool negated{false};
        std::vector<char> chars;
        std::vector<CharRange> ranges;
        std::vector<std::vector<std::shared_ptr<Node>>> branches;
    };

    std::shared_ptr<Node> root;
    bool allow_braces{true};
};

namespace {

using Node = PortableGlob::Impl::Node;
using TokenKind = PortableGlob::Impl::TokenKind;
using CharRange = PortableGlob::Impl::CharRange;

std::shared_ptr<Node> make_seq_node() {
    auto n = std::make_shared<Node>();
    n->kind = Node::Kind::Sequence;
    return n;
}

/// Проверка корректности паттерна по правилам PEP 639 / uv (порт portable_glob.rs).
void check_portable_glob(std::string_view glob, PortableGlobParser mode) {
    std::size_t pos = 0;
    bool start_or_slash = true;

    while (pos < glob.size()) {
        char c = glob[pos];
        if (c == '*') {
            std::size_t star_pos = pos;
            std::size_t star_run = 1;
            while (pos + 1 < glob.size() && glob[pos + 1] == '*') {
                ++star_run;
                ++pos;
            }
            if (star_run >= 3) {
                std::string msg = "Too many at stars at position " + std::to_string(star_pos) +
                                  " in glob `" + std::string(glob) + "`";
                throw PortableGlobError(PortableGlobError::Kind::TooManyStars,
                                        std::string(glob), star_pos, '*', msg);
            } else if (star_run == 2) {
                if (pos + 1 < glob.size() && glob[pos + 1] != '/') {
                    std::string msg = "Too many at stars at position " + std::to_string(star_pos) +
                                      " in glob `" + std::string(glob) + "`";
                    throw PortableGlobError(PortableGlobError::Kind::TooManyStars,
                                            std::string(glob), star_pos, '*', msg);
                }
            }
            start_or_slash = false;
            ++pos;
        } else if (c == '?' || c == '_' || c == '-') {
            start_or_slash = false;
            ++pos;
        } else if (c == '.') {
            if (start_or_slash && pos + 1 < glob.size() && glob[pos + 1] == '.') {
                std::string msg = "The parent directory operator (`..`) at position " +
                                  std::to_string(pos) + " is not allowed in glob `" +
                                  std::string(glob) + "`";
                throw PortableGlobError(PortableGlobError::Kind::ParentDirectory,
                                        std::string(glob), pos, '.', msg);
            }
            start_or_slash = false;
            ++pos;
        } else if (c == '/') {
            start_or_slash = true;
            ++pos;
        } else if (c == '[') {
            std::size_t inner_pos = pos + 1;
            bool closed = false;
            // Поддержка [!...] или [^...] в расширенном режиме, в PEP 639 '!' запрещён
            if (inner_pos < glob.size() && (glob[inner_pos] == '!' || glob[inner_pos] == '^')) {
                if (mode == PortableGlobParser::Pep639) {
                    std::string msg = "Invalid character `" + std::string(1, glob[inner_pos]) +
                                      "` in range at position " + std::to_string(inner_pos) +
                                      " in glob `" + std::string(glob) + "`";
                    throw PortableGlobError(PortableGlobError::Kind::InvalidCharacterRange,
                                            std::string(glob), inner_pos, glob[inner_pos], msg);
                }
                ++inner_pos;
            }
            while (inner_pos < glob.size()) {
                char rc = glob[inner_pos];
                if ((static_cast<unsigned char>(rc) >= 0x80) ||
                    std::isalnum(static_cast<unsigned char>(rc)) ||
                    rc == '_' || rc == '-' || rc == '.') {
                    // Разрешено (включая UTF-8 байты для корейского/японского/китайского)
                    ++inner_pos;
                } else if (rc == ']') {
                    closed = true;
                    ++inner_pos;
                    break;
                } else {
                    std::string msg = "Invalid character `" + std::string(1, rc) +
                                      "` in range at position " + std::to_string(inner_pos) +
                                      " in glob `" + std::string(glob) + "`";
                    throw PortableGlobError(PortableGlobError::Kind::InvalidCharacterRange,
                                            std::string(glob), inner_pos, rc, msg);
                }
            }
            if (!closed) {
                std::string msg = "Unclosed character range in glob `" + std::string(glob) + "`";
                throw PortableGlobError(PortableGlobError::Kind::InvalidCharacterRange,
                                        std::string(glob), pos, '[', msg);
            }
            pos = inner_pos;
            start_or_slash = false;
        } else if (c == '\\') {
            if (mode == PortableGlobParser::Pep639) {
                std::string msg = "Only forward slashes are allowed as path separator, invalid character at position " +
                                  std::to_string(pos) + " in glob `" + std::string(glob) + "`";
                throw PortableGlobError(PortableGlobError::Kind::InvalidBackslash,
                                        std::string(glob), pos, '\\', msg);
            } else {
                if (pos + 1 >= glob.size()) {
                    std::string msg = "Trailing backslash at position " + std::to_string(pos) +
                                      " in glob `" + std::string(glob) + "`";
                    throw PortableGlobError(PortableGlobError::Kind::TrailingEscape,
                                            std::string(glob), pos, '\\', msg);
                }
                char next_c = glob[pos + 1];
                std::size_t esc_pos = pos + 1;
                if (next_c == '/' || next_c == '\\') {
                    std::string msg = "Path separators can't be escaped, invalid character at position " +
                                      std::to_string(esc_pos) + " in glob `" + std::string(glob) + "`";
                    throw PortableGlobError(PortableGlobError::Kind::InvalidEscapee,
                                            std::string(glob), esc_pos, next_c, msg);
                }
                pos += 2;
                start_or_slash = false;
            }
        } else if ((static_cast<unsigned char>(c) >= 0x80) ||
                   std::isalnum(static_cast<unsigned char>(c)) ||
                   (mode == PortableGlobParser::Uv &&
                    (c == '~' || c == '+' || c == '@' || c == '%' || c == '=' ||
                     c == ',' || c == ':' || c == ';' || c == '#' || c == '!' ||
                     c == '^' || c == '$' || c == '&' || c == '(' || c == ')' ||
                     c == '\'' || c == '`' || c == ' '))) {
            start_or_slash = false;
            ++pos;
        } else {
            auto kind = (mode == PortableGlobParser::Pep639)
                            ? PortableGlobError::Kind::InvalidCharacter
                            : PortableGlobError::Kind::InvalidCharacterUv;
            std::string msg = "Invalid character `" + std::string(1, c) +
                              "` at position " + std::to_string(pos) +
                              " in glob `" + std::string(glob) + "`";
            throw PortableGlobError(kind, std::string(glob), pos, c, msg);
        }
    }
}

/// Генератор AST для glob-паттерна (поддерживает {a,b} чередование, [...], *, ?, **, \escape).
class AstCompiler {
public:
    AstCompiler(std::string_view s, bool backslash_escape, bool allow_braces)
        : s_(s), backslash_escape_(backslash_escape), allow_braces_(allow_braces) {}

    std::shared_ptr<Node> compile() {
        return parse_alternation(false);
    }

private:
    std::shared_ptr<Node> parse_alternation(bool in_brace) {
        auto alt = std::make_shared<Node>();
        alt->kind = Node::Kind::Alternation;

        while (true) {
            auto seq = parse_sequence(in_brace);
            alt->branches.push_back(std::move(seq));
            if (allow_braces_ && in_brace && pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (allow_braces_ && in_brace && pos_ < s_.size() && s_[pos_] == '}') {
                ++pos_;
            }
            break;
        }

        if (alt->branches.size() == 1) {
            auto seq_node = std::make_shared<Node>();
            seq_node->kind = Node::Kind::Sequence;
            seq_node->branches.push_back(std::move(alt->branches[0]));
            return seq_node;
        }
        return alt;
    }

    std::vector<std::shared_ptr<Node>> parse_sequence(bool in_brace) {
        std::vector<std::shared_ptr<Node>> nodes;
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if (allow_braces_ && in_brace && (c == ',' || c == '}')) {
                break;
            }
            if (c == '*') {
                if (pos_ + 1 < s_.size() && s_[pos_ + 1] == '*') {
                    pos_ += 2;
                    // В globset/PEP 639 `**/` может соответствовать нулю или нескольким каталогам.
                    if (pos_ < s_.size() && s_[pos_] == '/') {
                        ++pos_;
                        auto rec = std::make_shared<Node>();
                        rec->kind = Node::Kind::AnyRecursive;
                        auto slash = std::make_shared<Node>();
                        slash->kind = Node::Kind::Literal;
                        slash->literal = '/';
                        auto opt = std::make_shared<Node>();
                        opt->kind = Node::Kind::Alternation;
                        opt->branches.push_back({rec, slash});
                        opt->branches.push_back({});
                        nodes.push_back(std::move(opt));
                    } else {
                        auto n = std::make_shared<Node>();
                        n->kind = Node::Kind::AnyRecursive;
                        nodes.push_back(std::move(n));
                    }
                } else {
                    auto n = std::make_shared<Node>();
                    n->kind = Node::Kind::AnySeq;
                    nodes.push_back(std::move(n));
                    ++pos_;
                }
            } else if (c == '?') {
                auto n = std::make_shared<Node>();
                n->kind = Node::Kind::AnyOne;
                nodes.push_back(std::move(n));
                ++pos_;
            } else if (c == '[') {
                nodes.push_back(parse_char_class());
            } else if (c == '\\' && backslash_escape_ && pos_ + 1 < s_.size()) {
                ++pos_;
                auto n = std::make_shared<Node>();
                n->kind = Node::Kind::Literal;
                n->literal = s_[pos_++];
                nodes.push_back(std::move(n));
            } else if (allow_braces_ && c == '{') {
                ++pos_;
                nodes.push_back(parse_alternation(true));
            } else {
                auto n = std::make_shared<Node>();
                n->kind = Node::Kind::Literal;
                n->literal = c;
                nodes.push_back(std::move(n));
                ++pos_;
            }
        }
        return nodes;
    }

    std::shared_ptr<Node> parse_char_class() {
        auto n = std::make_shared<Node>();
        n->kind = Node::Kind::CharClass;
        ++pos_; // пропускаем '['
        if (pos_ < s_.size() && (s_[pos_] == '!' || s_[pos_] == '^')) {
            n->negated = true;
            ++pos_;
        }
        std::vector<char> items;
        while (pos_ < s_.size() && s_[pos_] != ']') {
            char c = s_[pos_++];
            if (c == '\\' && backslash_escape_ && pos_ < s_.size()) {
                c = s_[pos_++];
            }
            items.push_back(c);
        }
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
        }
        // Разбираем диапазоны a-z
        std::size_t i = 0;
        while (i < items.size()) {
            if (i + 2 < items.size() && items[i + 1] == '-') {
                unsigned char lo = static_cast<unsigned char>(items[i]);
                unsigned char hi = static_cast<unsigned char>(items[i + 2]);
                if (lo <= hi) {
                    n->ranges.push_back({lo, hi});
                } else {
                    n->ranges.push_back({hi, lo});
                }
                i += 3;
            } else {
                unsigned char ch = static_cast<unsigned char>(items[i]);
                n->ranges.push_back({ch, ch});
                i += 1;
            }
        }
        return n;
    }

    std::string_view s_;
    std::size_t pos_{0};
    bool backslash_escape_{false};
    bool allow_braces_{true};
};

/// Рекурсивное потоковое сопоставление AST (с мемоизацией по (node_id, pos) не требуется,
/// так как дерево небольшое, но применяем классический бэктрекинг с возвратом набора позиций).
struct Matcher {
    std::string_view text;

    bool match_char_class(const Node& n, char c) const {
        unsigned char uc = static_cast<unsigned char>(c);
        bool found = false;
        for (const auto& r : n.ranges) {
            if (uc >= r.lo && uc <= r.hi) {
                found = true;
                break;
            }
        }
        return n.negated ? !found : found;
    }

    /// Сопоставить последовательность узлов с текстом начиная с позиции `pos`,
    /// возвращая все возможные конечные позиции.
    void match_seq(const std::vector<std::shared_ptr<Node>>& seq,
                   std::size_t idx,
                   std::size_t pos,
                   std::vector<std::size_t>& out) const {
        if (idx == seq.size()) {
            out.push_back(pos);
            return;
        }
        const Node& node = *seq[idx];
        switch (node.kind) {
            case Node::Kind::Literal: {
                if (pos < text.size() && text[pos] == node.literal) {
                    match_seq(seq, idx + 1, pos + 1, out);
                }
                break;
            }
            case Node::Kind::AnyOne: {
                if (pos < text.size() && text[pos] != '/') {
                    match_seq(seq, idx + 1, pos + 1, out);
                }
                break;
            }
            case Node::Kind::AnySeq: {
                // 0..N символов не включая '/'
                std::size_t p = pos;
                while (true) {
                    match_seq(seq, idx + 1, p, out);
                    if (p < text.size() && text[p] != '/') {
                        ++p;
                    } else {
                        break;
                    }
                }
                break;
            }
            case Node::Kind::AnyRecursive: {
                // '**' соответствует любому количеству символов включая '/'
                for (std::size_t p = pos; p <= text.size(); ++p) {
                    match_seq(seq, idx + 1, p, out);
                }
                break;
            }
            case Node::Kind::CharClass: {
                if (pos < text.size() && text[pos] != '/' && match_char_class(node, text[pos])) {
                    match_seq(seq, idx + 1, pos + 1, out);
                }
                break;
            }
            case Node::Kind::Alternation: {
                std::vector<std::size_t> branch_ends;
                for (const auto& branch : node.branches) {
                    std::vector<std::size_t> ends;
                    match_seq(branch, 0, pos, ends);
                    branch_ends.insert(branch_ends.end(), ends.begin(), ends.end());
                }
                std::sort(branch_ends.begin(), branch_ends.end());
                branch_ends.erase(std::unique(branch_ends.begin(), branch_ends.end()), branch_ends.end());
                for (std::size_t end_pos : branch_ends) {
                    match_seq(seq, idx + 1, end_pos, out);
                }
                break;
            }
            case Node::Kind::Sequence: {
                std::vector<std::size_t> ends;
                match_seq(node.branches[0], 0, pos, ends);
                std::sort(ends.begin(), ends.end());
                ends.erase(std::unique(ends.begin(), ends.end()), ends.end());
                for (std::size_t end_pos : ends) {
                    match_seq(seq, idx + 1, end_pos, out);
                }
                break;
            }
        }
    }

    bool match_node(const Node& node, std::size_t pos, std::size_t& final_pos) const {
        if (node.kind == Node::Kind::Sequence) {
            std::vector<std::size_t> ends;
            for (const auto& seq : node.branches) {
                match_seq(seq, 0, pos, ends);
            }
            for (std::size_t e : ends) {
                if (e == text.size()) {
                    final_pos = e;
                    return true;
                }
            }
            if (!ends.empty()) {
                final_pos = ends[0];
            }
            return false;
        }
        if (node.kind == Node::Kind::Alternation) {
            for (const auto& br : node.branches) {
                std::vector<std::size_t> ends;
                match_seq(br, 0, pos, ends);
                for (std::size_t e : ends) {
                    if (e == text.size()) {
                        final_pos = e;
                        return true;
                    }
                }
            }
            return false;
        }
        return false;
    }

    /// Проверить, может ли паттерн соответствовать строке, начинающейся с `prefix`.
    bool can_consume_prefix(const Node& node, std::size_t pos, std::size_t prefix_len) const {
        if (pos >= prefix_len) {
            return true;
        }
        if (node.kind == Node::Kind::Sequence) {
            for (const auto& seq : node.branches) {
                if (can_consume_seq_prefix(seq, 0, pos, prefix_len)) {
                    return true;
                }
            }
            return false;
        }
        if (node.kind == Node::Kind::Alternation) {
            for (const auto& br : node.branches) {
                if (can_consume_seq_prefix(br, 0, pos, prefix_len)) {
                    return true;
                }
            }
            return false;
        }
        return false;
    }

    bool can_consume_seq_prefix(const std::vector<std::shared_ptr<Node>>& seq,
                                std::size_t idx,
                                std::size_t pos,
                                std::size_t prefix_len) const {
        if (pos >= prefix_len) {
            return true;
        }
        if (idx >= seq.size()) {
            return false;
        }
        const Node& node = *seq[idx];
        switch (node.kind) {
            case Node::Kind::Literal:
                if (pos < text.size() && text[pos] == node.literal) {
                    return can_consume_seq_prefix(seq, idx + 1, pos + 1, prefix_len);
                }
                return false;
            case Node::Kind::AnyOne:
                if (pos < text.size() && text[pos] != '/') {
                    return can_consume_seq_prefix(seq, idx + 1, pos + 1, prefix_len);
                }
                return false;
            case Node::Kind::AnySeq: {
                std::size_t p = pos;
                while (p < prefix_len && p < text.size() && text[p] != '/') {
                    ++p;
                    if (can_consume_seq_prefix(seq, idx + 1, p, prefix_len)) {
                        return true;
                    }
                }
                return can_consume_seq_prefix(seq, idx + 1, p, prefix_len);
            }
            case Node::Kind::AnyRecursive: {
                // '**' может поглотить остаток префикса.
                return true;
            }
            case Node::Kind::CharClass:
                if (pos < text.size() && text[pos] != '/' && match_char_class(node, text[pos])) {
                    return can_consume_seq_prefix(seq, idx + 1, pos + 1, prefix_len);
                }
                return false;
            case Node::Kind::Alternation: {
                for (const auto& br : node.branches) {
                    std::size_t cur = pos;
                    if (consume_branch_to_prefix(br, 0, cur, prefix_len)) {
                        while (cur < prefix_len && cur < text.size()) {
                            if (can_consume_seq_prefix(seq, idx + 1, cur, prefix_len)) {
                                return true;
                            }
                            ++cur;
                        }
                        if (can_consume_seq_prefix(seq, idx + 1, cur, prefix_len)) {
                            return true;
                        }
                    }
                }
                return false;
            }
            case Node::Kind::Sequence: {
                for (const auto& node_seq : node.branches) {
                    if (can_consume_seq_prefix(node_seq, 0, pos, prefix_len) &&
                        can_consume_seq_prefix(seq, idx + 1, pos, prefix_len)) {
                        return true;
                    }
                }
                return false;
            }
        }
        return false;
    }

    bool consume_branch_to_prefix(const std::vector<std::shared_ptr<Node>>& br,
                                  std::size_t idx,
                                  std::size_t& pos,
                                  std::size_t prefix_len) const {
        if (pos >= prefix_len) {
            return true;
        }
        if (idx >= br.size()) {
            return false;
        }
        const Node& node = *br[idx];
        switch (node.kind) {
            case Node::Kind::Literal:
                if (pos < text.size() && text[pos] == node.literal) {
                    ++pos;
                    return consume_branch_to_prefix(br, idx + 1, pos, prefix_len);
                }
                return false;
            case Node::Kind::AnyOne:
                if (pos < text.size() && text[pos] != '/') {
                    ++pos;
                    return consume_branch_to_prefix(br, idx + 1, pos, prefix_len);
                }
                return false;
            case Node::Kind::AnySeq: {
                while (pos < prefix_len && pos < text.size() && text[pos] != '/') {
                    ++pos;
                }
                return consume_branch_to_prefix(br, idx + 1, pos, prefix_len);
            }
            case Node::Kind::AnyRecursive:
                pos = prefix_len;
                return true;
            case Node::Kind::CharClass:
                if (pos < text.size() && text[pos] != '/' && match_char_class(node, text[pos])) {
                    ++pos;
                    return consume_branch_to_prefix(br, idx + 1, pos, prefix_len);
                }
                return false;
            case Node::Kind::Alternation:
                for (const auto& sub : node.branches) {
                    std::size_t saved = pos;
                    if (consume_branch_to_prefix(sub, 0, pos, prefix_len)) {
                        if (consume_branch_to_prefix(br, idx + 1, pos, prefix_len)) {
                            return true;
                        }
                    }
                    pos = saved;
                }
                return false;
            case Node::Kind::Sequence: {
                for (const auto& node_br : node.branches) {
                    std::size_t saved_pos = pos;
                    if (consume_branch_to_prefix(node_br, 0, pos, prefix_len) &&
                        consume_branch_to_prefix(br, idx + 1, pos, prefix_len)) {
                        return true;
                    }
                    pos = saved_pos;
                }
                return false;
            }
        }
        return false;
    }
};

/// Вспомогательная проверка: может ли glob-паттерн соответствовать
/// заданному префиксу каталога или содержать потенциальные совпадения в потомках.
bool glob_can_match_directory(const PortableGlob& glob, std::string_view dir_path) {
    (void)glob;
    (void)dir_path;
    return true;
}

} // anonymous namespace

// ============================================================
// PortableGlob
// ============================================================

PortableGlob PortableGlob::parse(std::string_view pattern, PortableGlobParser mode) {
    check_portable_glob(pattern, mode);

    auto impl = std::make_shared<Impl>();
    AstCompiler compiler(pattern, mode == PortableGlobParser::Uv, true /* allow_braces */);
    impl->root = compiler.compile();

    PortableGlob g;
    g.pattern_ = std::string(pattern);
    g.impl_ = std::move(impl);
    return g;
}

bool PortableGlob::is_match(std::string_view path) const {
    if (!impl_ || !impl_->root) {
        return path == pattern_;
    }
    Matcher m{path};
    std::size_t final_pos = 0;
    return m.match_node(*impl_->root, 0, final_pos);
}

bool PortableGlob::can_match_descendant(std::string_view dir_path) const {
    if (!impl_ || !impl_->root) {
        return false;
    }
    std::string probe(dir_path);
    probe.push_back('/');
    Matcher m{probe};
    return m.can_consume_prefix(*impl_->root, 0, probe.size());
}

// ============================================================
// GlobDirFilter
// ============================================================

GlobDirFilter GlobDirFilter::from_globs(const std::vector<PortableGlob>& globs) {
    GlobDirFilter filter;
    filter.globs_ = globs;
    return filter;
}

GlobDirFilter GlobDirFilter::from_patterns(const std::vector<std::string>& patterns,
                                           PortableGlobParser mode) {
    std::vector<PortableGlob> globs;
    globs.reserve(patterns.size());
    for (const auto& p : patterns) {
        globs.push_back(PortableGlob::parse(p, mode));
    }
    return from_globs(globs);
}

bool GlobDirFilter::match_file(std::string_view path) const {
    for (const auto& g : globs_) {
        if (g.is_match(path)) {
            return true;
        }
    }
    return false;
}

bool GlobDirFilter::match_path(std::string_view path, bool is_dir) const {
    if (match_file(path)) {
        return true;
    }
    if (is_dir) {
        return match_directory(path);
    }
    return false;
}

bool GlobDirFilter::match_directory(std::string_view path) const {
    if (path.empty()) {
        return true;
    }
    for (const auto& g : globs_) {
        if (g.is_match(path) || g.can_match_descendant(path)) {
            return true;
        }
    }
    return false;
}

// ============================================================
// Совместимость со старыми API yv::globfilter
// ============================================================

bool is_glob(std::string_view s) {
    return s.find('*') != std::string_view::npos ||
           s.find('?') != std::string_view::npos ||
           s.find('[') != std::string_view::npos ||
           s.find('{') != std::string_view::npos;
}

bool matches(std::string_view pattern, std::string_view text) {
    if (!is_glob(pattern) && pattern.find('\\') == std::string_view::npos) {
        return pattern == text;
    }
    // В старом API '*' и '?' матчили любые символы (в том числе '/'),
    // а '[...]' и '{a,b}' и '\' поддерживались.
    // Используем AST-компилятор с allow_braces=true, но для совместимости
    // заменяем '**' на AnyRecursive, а одиночный '*' обрабатываем через AnyRecursive,
    // только если паттерн не содержит '/'; если содержит '/', '*' не пересекает '/'.
    bool pattern_has_slash = pattern.find('/') != std::string_view::npos;
    if (!pattern_has_slash) {
        // Прямое сопоставление без учёта '/'
        std::string pat_cross(pattern);
        // Заменяем одиночные '*' не являющиеся частью '**' на '**'
        std::string norm;
        norm.reserve(pattern.size() * 2);
        for (std::size_t i = 0; i < pat_cross.size(); ++i) {
            if (pat_cross[i] == '*' && (i + 1 >= pat_cross.size() || pat_cross[i + 1] != '*')) {
                norm += "**";
            } else {
                norm.push_back(pat_cross[i]);
            }
        }
        AstCompiler compiler(norm, true, true);
        auto root = compiler.compile();
        Matcher m{text};
        std::size_t fp = 0;
        return m.match_node(*root, 0, fp);
    }

    AstCompiler compiler(pattern, true, true);
    auto root = compiler.compile();
    Matcher m{text};
    std::size_t fp = 0;
    return m.match_node(*root, 0, fp);
}

std::vector<std::string> filter(const std::vector<std::string>& patterns,
                                const std::vector<std::string>& texts) {
    std::vector<std::string> result;
    for (const auto& t : texts) {
        for (const auto& p : patterns) {
            if (matches(p, t)) {
                result.push_back(t);
                break;
            }
        }
    }
    return result;
}

} // namespace yv::globfilter
