#include "yv/pep440.hpp"
#include <algorithm>
#include <cctype>
#include <deque>
#include <sstream>

namespace yv {

// ============================================================
// Version
// ============================================================

Version::Version() = default;

Version::Version(std::vector<uint64_t> release) : release_(std::move(release)) {}

Version Version::parse(std::string_view s) {
    detail::VersionParser parser(s);
    return parser.parse();
}

Version& Version::with_epoch(uint64_t e) { epoch_ = e; return *this; }
Version& Version::with_pre(std::optional<Prerelease> p) { pre_ = p; return *this; }
Version& Version::with_post(std::optional<uint64_t> p) { post_ = p; return *this; }
Version& Version::with_dev(std::optional<uint64_t> d) { dev_ = d; return *this; }
Version& Version::with_local(LocalVersion lv) { local_ = std::move(lv); return *this; }
Version& Version::without_local() { local_ = LocalVersion::empty(); return *this; }

Version Version::with_release(std::vector<uint64_t> release) const {
    Version v = *this;
    v.release_ = std::move(release);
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
    while (!r.empty() && r.back() == 0) r.pop_back();
    if (r.empty()) r.push_back(0);
    Version v;
    v.epoch_ = epoch_;
    v.release_ = std::move(r);
    return v;
}

Version Version::without_trailing_zeros() const {
    auto r = release_;
    while (!r.empty() && r.back() == 0) r.pop_back();
    if (r.empty()) r.push_back(0);
    Version v = *this;
    v.release_ = std::move(r);
    return v;
}

std::strong_ordering Version::operator<=>(const Version& other) const {
    // Epoch comparison
    if (auto cmp = epoch_ <=> other.epoch_; cmp != std::strong_ordering::equal) return cmp;

    // Release segment comparison (numeric)
    if (auto cmp = compare_release(release_, other.release_); cmp != std::strong_ordering::equal) return cmp;

    // Pre-release: absence > presence
    if (pre_.has_value() != other.pre_.has_value()) {
        return pre_.has_value() ? std::strong_ordering::less : std::strong_ordering::greater;
    }
    if (pre_.has_value() && other.pre_.has_value()) {
        if (auto cmp = pre_->kind <=> other.pre_->kind; cmp != std::strong_ordering::equal) return cmp;
        if (auto cmp = pre_->number <=> other.pre_->number; cmp != std::strong_ordering::equal) return cmp;
    }

    // Post-release: absence > presence
    if (post_.has_value() != other.post_.has_value()) {
        return post_.has_value() ? std::strong_ordering::less : std::strong_ordering::greater;
    }
    if (post_.has_value() && other.post_.has_value()) {
        if (auto cmp = *post_ <=> *other.post_; cmp != std::strong_ordering::equal) return cmp;
    }

    // Dev-release: absence > presence
    if (dev_.has_value() != other.dev_.has_value()) {
        return dev_.has_value() ? std::strong_ordering::less : std::strong_ordering::greater;
    }
    if (dev_.has_value() && other.dev_.has_value()) {
        if (auto cmp = *dev_ <=> *other.dev_; cmp != std::strong_ordering::equal) return cmp;
    }

    // Local version comparison
    return local_ <=> other.local_;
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
        oss << prerelease_kind_str(pre_->kind);
        if (pre_->number > 0) oss << pre_->number;
    }
    if (post_) oss << ".post" << *post_;
    if (dev_) oss << ".dev" << *dev_;
    if (!local_.is_empty()) {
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

// ============================================================
// local_version_to_string
// ============================================================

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
    // Strip whitespace
    auto trimmed = s;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front())))
        trimmed.remove_prefix(1);
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
        trimmed.remove_suffix(1);

    // Find the operator
    std::string_view op_str;
    std::string_view ver_str;
    Operator op;

    // Try 3-char operator first (===)
    if (trimmed.size() >= 3 && trimmed.substr(0, 3) == "===") {
        op_str = "===";
        ver_str = trimmed.substr(3);
    }
    // Try 2-char operators
    if (op_str.empty() && trimmed.size() >= 2) {
        auto two = trimmed.substr(0, 2);
        if (two == "==" || two == "!=" || two == "<=" || two == ">=" || two == "~=") {
            op_str = two;
            ver_str = trimmed.substr(2);
        }
    }
    if (op_str.empty() && !trimmed.empty()) {
        auto one = trimmed.substr(0, 1);
        if (one == "<" || one == ">") {
            op_str = one;
            ver_str = trimmed.substr(1);
        }
    }

    // Default to == if no operator found
    if (op_str.empty()) {
        op_str = "==";
        ver_str = trimmed;
    }

    auto parsed_op = parse_operator(op_str);
    if (!parsed_op) throw VersionSpecifierParseError("Unknown operator: " + std::string(op_str));
    op = *parsed_op;

    // Strip whitespace from version string
    while (!ver_str.empty() && std::isspace(static_cast<unsigned char>(ver_str.front())))
        ver_str.remove_prefix(1);

    // Check for wildcard
    if (!ver_str.empty() && ver_str.back() == '*') {
        ver_str.remove_suffix(1);
        op = operator_to_star(op).value_or(op);
    }

    if (ver_str.empty()) throw VersionSpecifierParseError("Empty version in specifier");

    Version ver = Version::parse(ver_str);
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

bool VersionSpecifier::contains(const Version& version) const {
    using enum Operator;
    auto cmp = version <=> version_;
    switch (operator_) {
        case Equal:
            return cmp == std::strong_ordering::equal;
        case EqualStar: {
            // Star match: check that release prefix matches
            auto rel = version_.release_numbers();
            auto vrel = version.release_numbers();
            if (vrel.size() < rel.size()) return false;
            for (size_t i = 0; i < rel.size(); ++i) {
                if (vrel[i] != rel[i]) return false;
            }
            return true;
        }
        case ExactEqual:
            return cmp == std::strong_ordering::equal;
        case NotEqual:
            return cmp != std::strong_ordering::equal;
        case NotEqualStar: {
            auto rel = version_.release_numbers();
            auto vrel = version.release_numbers();
            if (vrel.size() < rel.size()) return true;
            for (size_t i = 0; i < rel.size(); ++i) {
                if (vrel[i] != rel[i]) return true;
            }
            return false;
        }
        case TildeEqual: {
            // ~= X.Y: >= X.Y, == X.*
            if (cmp == std::strong_ordering::less) return false;
            auto rel = version_.release_numbers();
            // Last specified component must match
            size_t len = rel.size() >= 2 ? rel.size() - 1 : rel.size();
            auto vrel = version.release_numbers();
            for (size_t i = 0; i < len && i < vrel.size(); ++i) {
                if (i < rel.size() && vrel[i] != rel[i]) return false;
            }
            return true;
        }
        case LessThan:
            return cmp == std::strong_ordering::less;
        case LessThanEqual:
            return cmp == std::strong_ordering::less || cmp == std::strong_ordering::equal;
        case GreaterThan:
            return cmp == std::strong_ordering::greater;
        case GreaterThanEqual:
            return cmp == std::strong_ordering::greater || cmp == std::strong_ordering::equal;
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
    return std::string(operator_str(operator_)) + version_.to_string();
}

bool VersionSpecifier::operator==(const VersionSpecifier& other) const {
    return operator_ == other.operator_ && version_ == other.version_;
}

auto VersionSpecifier::operator<=>(const VersionSpecifier& other) const {
    if (auto cmp = operator_ <=> other.operator_; cmp != 0) return cmp;
    return version_ <=> other.version_;
}

// Extended query methods
bool VersionSpecifier::is_simple() const {
    return operator_ == Operator::Equal;
}

bool VersionSpecifier::is_strict() const {
    return operator_ == Operator::ExactEqual;
}

bool VersionSpecifier::is_compatible() const {
    return operator_ == Operator::TildeEqual;
}

std::string VersionSpecifier::operator_string() const {
    return std::string(operator_str(operator_));
}

// ============================================================
// VersionSpecifiers
// ============================================================

VersionSpecifiers::VersionSpecifiers(std::vector<VersionSpecifier> specs)
    : specifiers_(std::move(specs)) {}

VersionSpecifiers VersionSpecifiers::parse(std::string_view s) {
    std::vector<VersionSpecifier> specs;
    if (s.empty()) return VersionSpecifiers(specs);

    // Split by comma
    std::string_view remaining = s;
    while (!remaining.empty()) {
        // Find next comma
        auto pos = remaining.find(',');
        std::string_view part;
        if (pos != std::string_view::npos) {
            part = remaining.substr(0, pos);
            remaining = remaining.substr(pos + 1);
        } else {
            part = remaining;
            remaining = {};
        }

        // Trim
        while (!part.empty() && std::isspace(static_cast<unsigned char>(part.front())))
            part.remove_prefix(1);
        while (!part.empty() && std::isspace(static_cast<unsigned char>(part.back())))
            part.remove_suffix(1);

        if (!part.empty()) {
            specs.push_back(VersionSpecifier::parse(part));
        }
    }

    return VersionSpecifiers(specs);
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

// Extended operations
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
    // Check if there exists a version satisfying both
    // Conservative: if bounds overlap, they might be compatible
    if (is_empty() || other.is_empty()) return true;
    return true; // Conservative: assume compatible unless proven otherwise
}

VersionSpecifiers VersionSpecifiers::simplify() const {
    // Remove redundant specifiers (e.g., >=1.0 and >0.9 -> just >=1.0)
    // For now, return copy
    return *this;
}

// ============================================================
// VersionBounds
// ============================================================

VersionBounds VersionSpecifiers::to_bounds() const {
    // Not implemented yet - return empty bounds
    (void)this;
    return VersionBounds{};
}

// ============================================================
// VersionParser
// ============================================================

namespace detail {

VersionParser::VersionParser(std::string_view input) : input_(input) {}

Version VersionParser::parse() {
    parse_epoch_and_initial_release();
    if (is_done()) return into_pattern().version;

    // Check for wildcard
    if (!is_done() && byte() == '*') {
        return into_pattern().version; // wildcard not allowed in plain parse
    }

    // pre-release
    if (peek_ignore_ascii_case("a") || peek_ignore_ascii_case("alpha") ||
        peek_ignore_ascii_case("b") || peek_ignore_ascii_case("beta") ||
        peek_ignore_ascii_case("rc") || peek_ignore_ascii_case("c") ||
        peek_ignore_ascii_case("pre") || peek_ignore_ascii_case("preview")) {
        parse_pre();
    }

    if (is_done()) return into_pattern().version;

    // post-release
    if (peek_ignore_ascii_case("post") || peek_ignore_ascii_case("rev") ||
        peek_ignore_ascii_case("r") || (byte() == '-')) {
        parse_post();
    }

    if (is_done()) return into_pattern().version;

    // dev-release
    if (peek_ignore_ascii_case("dev")) {
        parse_dev();
    }

    if (is_done()) return into_pattern().version;

    // local version
    if (byte() == '+') {
        parse_local();
    }

    return into_pattern().version;
}

VersionPattern VersionParser::parse_pattern() {
    parse();
    if (!is_done() && byte() == '*') {
        wildcard_ = true;
        bump_if_char('*');
    }
    return into_pattern();
}

VersionPattern VersionParser::into_pattern() {
    Version v{std::move(release_)};
    v.epoch_ = epoch_;
    v.pre_ = pre_;
    v.post_ = post_;
    v.dev_ = dev_;
    v.local_ = LocalVersion{std::move(local_), LocalVersionKind::Segments};
    return wildcard_ ? VersionPattern::wildcard_pattern(std::move(v)) : VersionPattern::verbatim(std::move(v));
}

std::optional<VersionPattern> VersionParser::parse_fast() {
    // Fast path for simple versions like "1.2.3"
    size_t saved_pos = pos_;
    release_.clear();
    epoch_ = 0;
    pre_ = std::nullopt;
    post_ = std::nullopt;
    dev_ = std::nullopt;

    // Parse release numbers separated by dots
    auto num = parse_number();
    if (!num) return std::nullopt;
    release_.push_back(*num);

    while (!is_done() && byte() == '.') {
        bump_if_char('.');
        num = parse_number();
        if (!num) { pos_ = saved_pos; return std::nullopt; }
        release_.push_back(*num);
    }

    // Check nothing extra follows
    if (is_done()) return into_pattern();
    pos_ = saved_pos;
    return std::nullopt;
}

void VersionParser::parse_epoch_and_initial_release() {
    // Check for epoch
    auto saved = pos_;
    auto num = parse_number();
    if (num && !is_done() && byte() == '!') {
        epoch_ = *num;
        bump_if_char('!');
    } else {
        pos_ = saved;
    }

    // Parse first release number
    num = parse_number();
    if (!num) throw VersionParseError("Expected version number");
    release_.push_back(*num);

    parse_rest_of_release();
}

void VersionParser::parse_rest_of_release() {
    while (!is_done() && byte() == '.') {
        bump_if_char('.');
        if (is_done()) break;
        auto num = parse_number();
        if (!num) break;
        release_.push_back(*num);
    }
}

bool VersionParser::parse_wildcard() {
    if (!is_done() && byte() == '*') {
        bump_if_char('*');
        wildcard_ = true;
        return true;
    }
    return false;
}

void VersionParser::parse_pre() {
    if (is_done()) return;

    PrereleaseKind kind;
    if (peek_ignore_ascii_case("alpha") || peek_ignore_ascii_case("a")) {
        kind = PrereleaseKind::Alpha;
        // Consume alpha/a
        if (peek_char_ignore_case('a')) {
            bump_if_char('a');
            if (peek_ignore_ascii_case("lpha")) {
                for (int i = 0; i < 4 && !is_done(); ++i) bump_if_char(input_[pos_]);
            }
        }
    } else if (peek_ignore_ascii_case("beta") || peek_ignore_ascii_case("b")) {
        kind = PrereleaseKind::Beta;
        if (peek_char_ignore_case('b')) {
            bump_if_char('b');
            if (peek_ignore_ascii_case("eta")) {
                for (int i = 0; i < 3 && !is_done(); ++i) bump_if_char(input_[pos_]);
            }
        }
    } else if (peek_ignore_ascii_case("rc") || peek_ignore_ascii_case("c") ||
               peek_ignore_ascii_case("pre") || peek_ignore_ascii_case("preview")) {
        kind = PrereleaseKind::Rc;
        if (peek_ignore_ascii_case("rc")) { bump_if_char('r'); bump_if_char('c'); }
        else if (peek_ignore_ascii_case("preview")) {
            for (int i = 0; i < 7; ++i) if (!is_done()) bump_if_char(input_[pos_]);
        } else if (peek_ignore_ascii_case("pre")) {
            for (int i = 0; i < 3; ++i) if (!is_done()) bump_if_char(input_[pos_]);
        } else if (peek_char_ignore_case('c')) { bump_if_char('c'); }
    } else {
        return;
    }

    uint64_t number = 0;
    auto num = parse_number();
    if (num) number = *num;

    pre_ = Prerelease{kind, number};
}

void VersionParser::parse_post() {
    if (peek_ignore_ascii_case("post")) {
        bump_if("post");
    } else if (peek_ignore_ascii_case("rev")) {
        bump_if("rev");
    } else if (peek_ignore_ascii_case("r")) {
        bump_if_char('r');
    } else if (byte() == '-') {
        bump_if_char('-');
    }

    // Optional dot
    if (!is_done() && byte() == '.') bump_if_char('.');

    uint64_t number = 0;
    auto num = parse_number();
    if (num) number = *num;

    post_ = number;
}

void VersionParser::parse_dev() {
    bump_if("dev");
    if (!is_done() && byte() == '.') bump_if_char('.');

    uint64_t number = 0;
    auto num = parse_number();
    if (num) number = *num;

    dev_ = number;
}

void VersionParser::parse_local() {
    if (byte() == '+') bump_if_char('+');

    while (!is_done()) {
        // Try numeric segment
        auto saved = pos_;
        auto num = parse_number();
        if (num) {
            local_.push_back(LocalSegment{*num});
        } else {
            pos_ = saved;
            // String segment
            std::string seg;
            while (!is_done() && byte() != '.' && byte() != '+' &&
                   !(byte() >= '0' && byte() <= '9')) {
                seg += static_cast<char>(byte());
                bump_if_char(byte());
            }
            if (!seg.empty()) {
                local_.push_back(LocalSegment{seg});
            } else {
                // Alphanumeric segment
                while (!is_done() && byte() != '.' && byte() != '+') {
                    seg += static_cast<char>(byte());
                    bump_if_char(byte());
                }
                if (!seg.empty()) local_.push_back(LocalSegment{seg});
            }
        }

        if (!is_done() && byte() == '.') bump_if_char('.');
    }
}

std::optional<uint64_t> VersionParser::parse_number() {
    if (is_done()) return std::nullopt;
    if (!std::isdigit(static_cast<unsigned char>(byte()))) return std::nullopt;

    uint64_t val = 0;
    while (!is_done() && std::isdigit(static_cast<unsigned char>(byte()))) {
        val = val * 10 + (byte() - '0');
        bump_if_char(byte());
    }
    return val;
}

void VersionParser::bump_while(auto predicate) {
    while (!is_done() && predicate(byte())) {
        bump_if_char(byte());
    }
}

bool VersionParser::bump_if(std::string_view s) {
    if (pos_ + s.size() > input_.size()) return false;
    if (input_.substr(pos_, s.size()) == s) {
        pos_ += s.size();
        return true;
    }
    return false;
}

bool VersionParser::bump_if_char(char c) {
    if (!is_done() && byte() == c) {
        ++pos_;
        return true;
    }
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
        if (!is_done() && byte() == b) {
            bump_if_char(static_cast<char>(b));
            return b;
        }
    }
    return std::nullopt;
}

void VersionParser::unbump() { if (pos_ > 0) --pos_; }
void VersionParser::reset(size_t offset) { pos_ = offset; }
uint8_t VersionParser::byte() const { return static_cast<uint8_t>(input_[pos_]); }
bool VersionParser::is_done() const { return pos_ >= input_.size(); }

bool VersionParser::starts_with_ignore_ascii_case(std::string_view needle, std::string_view haystack) const {
    if (needle.size() > haystack.size()) return false;
    for (size_t i = 0; i < needle.size(); ++i) {
        char n = static_cast<char>(std::tolower(static_cast<unsigned char>(needle[i])));
        char h = static_cast<char>(std::tolower(static_cast<unsigned char>(haystack[i])));
        if (n != h) return false;
    }
    return true;
}

uint64_t VersionParser::parse_u64(std::span<const uint8_t> digits) {
    uint64_t val = 0;
    for (auto d : digits) {
        val = val * 10 + (d - '0');
    }
    return val;
}

// Additional parser helpers
bool VersionParser::peek_ignore_ascii_case(std::string_view s) const {
    if (pos_ + s.size() > input_.size()) return false;
    return starts_with_ignore_ascii_case(s, input_.substr(pos_));
}

bool VersionParser::peek_char_ignore_case(char c) const {
    if (is_done()) return false;
    return std::tolower(static_cast<unsigned char>(byte())) == std::tolower(static_cast<unsigned char>(c));
}

char VersionParser::peek_non_space() const {
    size_t p = pos_;
    while (p < input_.size() && std::isspace(static_cast<unsigned char>(input_[p]))) ++p;
    if (p >= input_.size()) return '\0';
    return static_cast<char>(input_[p]);
}

} // namespace detail

} // namespace yv
