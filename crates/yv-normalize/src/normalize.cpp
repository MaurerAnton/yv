#include "yv/normalize.hpp"

namespace yv {

namespace {

inline bool is_ascii_alnum(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

inline bool is_separator(char c) noexcept {
    return c == '-' || c == '_' || c == '.';
}

std::string format_invalid_name_msg(std::string_view name) {
    return "Not a valid package or extra name: \"" + std::string(name) +
           "\". Names must start and end with a letter or "
           "digit and may only contain -, _, ., and alphanumeric characters.";
}

} // namespace

// ============================================================================
// Ошибки
// ============================================================================

InvalidNameError::InvalidNameError(std::string invalid_name)
    : std::runtime_error(format_invalid_name_msg(invalid_name)),
      invalid_name_(std::move(invalid_name)) {}

InvalidPipGroupPathError::InvalidPipGroupPathError(std::string bad_path)
    : std::runtime_error(
          "The `--group` path is required to end in `pyproject.toml` for compatibility with pip; got: " +
          bad_path),
      bad_path_(std::move(bad_path)) {}

InvalidPipGroupError::InvalidPipGroupError(const InvalidNameError& e)
    : std::runtime_error(e.what()), kind_(Kind::Name) {}

InvalidPipGroupError::InvalidPipGroupError(const InvalidPipGroupPathError& e)
    : std::runtime_error(e.what()), kind_(Kind::Path) {}

InvalidVariantComponent::InvalidVariantComponent(Kind kind, std::string value)
    : std::runtime_error(
          kind == Kind::InvalidNamespace
              ? "Invalid variant namespace: `" + value + "`"
              : kind == Kind::InvalidFeature
                    ? "Invalid variant feature: `" + value + "`"
                    : "Invalid variant value: `" + value + "`"),
      kind_(kind),
      value_(std::move(value)) {}

// ============================================================================
// Валидация и нормализация PEP 503
// ============================================================================

bool is_valid_name(std::string_view name) noexcept {
    if (name.empty()) return false;
    if (!is_ascii_alnum(name.front()) || !is_ascii_alnum(name.back())) return false;
    for (char c : name) {
        if (!is_ascii_alnum(c) && !is_separator(c)) return false;
    }
    return true;
}

bool is_normalized_name(std::string_view name) {
    if (name.empty()) throw InvalidNameError(std::string(name));
    if (!is_ascii_alnum(name.front())) throw InvalidNameError(std::string(name));

    char last = '\0';
    for (char c : name) {
        if (c >= 'A' && c <= 'Z') {
            // Есть заглавные символы — требуется нормализация.
            if (!is_ascii_alnum(name.back())) throw InvalidNameError(std::string(name));
            return false;
        }
        if (is_ascii_alnum(c)) {
            last = c;
            continue;
        }
        if (c == '_' || c == '.') {
            if (!is_ascii_alnum(name.back())) throw InvalidNameError(std::string(name));
            return false;
        }
        if (c == '-') {
            if (last == '\0') throw InvalidNameError(std::string(name));
            if (last == '-') {
                if (!is_ascii_alnum(name.back())) throw InvalidNameError(std::string(name));
                return false;
            }
            last = c;
            continue;
        }
        throw InvalidNameError(std::string(name));
    }

    if (!is_ascii_alnum(last)) throw InvalidNameError(std::string(name));
    return true;
}

std::string validate_and_normalize(std::string_view name) {
    if (name.empty()) throw InvalidNameError(std::string(name));

    std::string normalized;
    normalized.reserve(name.size());

    char last = '\0';
    for (char c : name) {
        if (c >= 'A' && c <= 'Z') {
            normalized.push_back(static_cast<char>(c - 'A' + 'a'));
            last = c;
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            normalized.push_back(c);
            last = c;
        } else if (is_separator(c)) {
            if (last == '\0') throw InvalidNameError(std::string(name));
            if (last == '-' || last == '_' || last == '.') {
                // Схлопываем серии разделителей.
            } else {
                normalized.push_back('-');
            }
            last = c;
        } else {
            throw InvalidNameError(std::string(name));
        }
    }

    if (last == '-' || last == '_' || last == '.') {
        throw InvalidNameError(std::string(name));
    }

    return normalized;
}

// ============================================================================
// PackageName
// ============================================================================

PackageName::PackageName(std::string raw) : raw_(std::move(raw)) {
    if (raw_.empty()) return;
    if (is_valid_name(raw_)) {
        normalized_ = validate_and_normalize(raw_);
    } else {
        // Режим обратной совместимости: нормализуем известные символы, не бросая.
        std::string r;
        r.reserve(raw_.size());
        bool last_sep = false;
        for (char c : raw_) {
            char lc = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
            if (lc == '_' || lc == '.' || lc == '-') {
                if (!r.empty() && !last_sep) r.push_back('-');
                last_sep = true;
            } else {
                r.push_back(lc);
                last_sep = false;
            }
        }
        normalized_ = std::move(r);
    }
}

PackageName PackageName::parse(std::string_view name) {
    return PackageName(ValidatedTag{}, validate_and_normalize(name));
}

std::optional<PackageName> PackageName::try_parse(std::string_view name) noexcept {
    if (!is_valid_name(name)) return std::nullopt;
    return PackageName(ValidatedTag{}, validate_and_normalize(name));
}

std::string PackageName::normalize(std::string_view name) {
    return validate_and_normalize(name);
}

std::string PackageName::as_dist_info_name() const {
    std::string out = normalized_;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// ============================================================================
// ExtraName
// ============================================================================

ExtraName ExtraName::parse(std::string_view name) {
    return ExtraName(ValidatedTag{}, validate_and_normalize(name));
}

std::optional<ExtraName> ExtraName::try_parse(std::string_view name) noexcept {
    if (!is_valid_name(name)) return std::nullopt;
    return ExtraName(ValidatedTag{}, validate_and_normalize(name));
}

std::string ExtraName::as_dist_info_name() const {
    std::string out = normalized_;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// ============================================================================
// GroupName / PipGroupName / DEV_DEPENDENCIES / DefaultExtras / DefaultGroups
// ============================================================================

GroupName GroupName::parse(std::string_view name) {
    return GroupName(ValidatedTag{}, validate_and_normalize(name));
}

std::optional<GroupName> GroupName::try_parse(std::string_view name) noexcept {
    if (!is_valid_name(name)) return std::nullopt;
    return GroupName(ValidatedTag{}, validate_and_normalize(name));
}

std::string GroupName::as_dist_info_name() const {
    std::string out = normalized_;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

PipGroupName PipGroupName::parse(std::string_view path_and_name) {
    // Синтаксис: `<path>:<name>` или `<name>`.
    // `:` недопустим в имени группы, поэтому ищем последний `:`.
    auto sep = path_and_name.rfind(':');
    if (sep != std::string_view::npos) {
        std::string_view path = path_and_name.substr(0, sep);
        std::string_view name = path_and_name.substr(sep + 1);
        if (!path.ends_with("pyproject.toml")) {
            throw InvalidPipGroupPathError(std::string(path));
        }
        try {
            return PipGroupName{std::filesystem::path(path), GroupName::parse(name)};
        } catch (const InvalidNameError& e) {
            throw InvalidPipGroupError(e);
        }
    }
    try {
        return PipGroupName{std::nullopt, GroupName::parse(path_and_name)};
    } catch (const InvalidNameError& e) {
        throw InvalidPipGroupError(e);
    }
}

std::optional<PipGroupName> PipGroupName::try_parse(std::string_view path_and_name) noexcept {
    try {
        return parse(path_and_name);
    } catch (...) {
        return std::nullopt;
    }
}

std::string PipGroupName::to_string() const {
    if (path.has_value()) {
        return path->string() + ":" + name.as_str();
    }
    return name.as_str();
}

std::string DefaultExtras::to_string() const {
    if (kind_ == Kind::All) return "all";
    std::string out = "[";
    for (std::size_t i = 0; i < extras_.size(); ++i) {
        if (i > 0) out += ", ";
        out += "\"";
        out += extras_[i].as_str();
        out += "\"";
    }
    out += "]";
    return out;
}

DefaultGroups DefaultGroups::from_groups(std::vector<GroupName> groups) {
    std::sort(groups.begin(), groups.end());
    groups.erase(std::unique(groups.begin(), groups.end()), groups.end());
    return DefaultGroups(Kind::List, std::move(groups));
}

std::string DefaultGroups::to_string() const {
    if (kind_ == Kind::All) return "all";
    std::string out = "[";
    for (std::size_t i = 0; i < groups_.size(); ++i) {
        if (i > 0) out += ", ";
        out += "\"";
        out += groups_[i].as_str();
        out += "\"";
    }
    out += "]";
    return out;
}

// ============================================================================
// PEP 825 wheel variant компоненты
// ============================================================================

namespace {

bool valid_variant_component(std::string_view value, bool allow_period) noexcept {
    if (value.empty()) return false;
    for (char c : value) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
                  (allow_period && c == '.');
        if (!ok) return false;
    }
    return true;
}

} // namespace

VariantNamespace::VariantNamespace(std::string value) {
    if (!valid_variant_component(value, false)) {
        throw InvalidVariantComponent(InvalidVariantComponent::Kind::InvalidNamespace,
                                      std::move(value));
    }
    value_ = std::move(value);
}

VariantNamespace VariantNamespace::parse(std::string_view value) {
    if (!valid_variant_component(value, false)) {
        throw InvalidVariantComponent(InvalidVariantComponent::Kind::InvalidNamespace,
                                      std::string(value));
    }
    VariantNamespace v;
    v.value_ = std::string(value);
    return v;
}

std::optional<VariantNamespace> VariantNamespace::try_parse(std::string_view value) noexcept {
    if (!valid_variant_component(value, false)) return std::nullopt;
    VariantNamespace v;
    v.value_ = std::string(value);
    return v;
}

VariantNamespace VariantNamespace::from_static(std::string_view value) {
    return parse(value);
}

VariantFeature::VariantFeature(std::string value) {
    if (!valid_variant_component(value, false)) {
        throw InvalidVariantComponent(InvalidVariantComponent::Kind::InvalidFeature,
                                      std::move(value));
    }
    value_ = std::move(value);
}

VariantFeature VariantFeature::parse(std::string_view value) {
    if (!valid_variant_component(value, false)) {
        throw InvalidVariantComponent(InvalidVariantComponent::Kind::InvalidFeature,
                                      std::string(value));
    }
    VariantFeature v;
    v.value_ = std::string(value);
    return v;
}

std::optional<VariantFeature> VariantFeature::try_parse(std::string_view value) noexcept {
    if (!valid_variant_component(value, false)) return std::nullopt;
    VariantFeature v;
    v.value_ = std::string(value);
    return v;
}

VariantFeature VariantFeature::from_static(std::string_view value) {
    return parse(value);
}

VariantValue::VariantValue(std::string value) {
    if (!valid_variant_component(value, true)) {
        throw InvalidVariantComponent(InvalidVariantComponent::Kind::InvalidValue,
                                      std::move(value));
    }
    value_ = std::move(value);
}

VariantValue VariantValue::parse(std::string_view value) {
    if (!valid_variant_component(value, true)) {
        throw InvalidVariantComponent(InvalidVariantComponent::Kind::InvalidValue,
                                      std::string(value));
    }
    VariantValue v;
    v.value_ = std::string(value);
    return v;
}

std::optional<VariantValue> VariantValue::try_parse(std::string_view value) noexcept {
    if (!valid_variant_component(value, true)) return std::nullopt;
    VariantValue v;
    v.value_ = std::string(value);
    return v;
}

VariantValue VariantValue::from_static(std::string_view value) {
    return parse(value);
}

} // namespace yv
