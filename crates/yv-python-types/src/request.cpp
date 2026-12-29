#include "yv/python_types/request.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace yv::python {

namespace {

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

bool is_all_digits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return std::isdigit(c) != 0;
    });
}

std::optional<uint8_t> parse_u8(std::string_view s) {
    if (!is_all_digits(s) || s.size() > 3) return std::nullopt;
    unsigned v = 0;
    for (char c : s) v = v * 10 + static_cast<unsigned>(c - '0');
    if (v > 255) return std::nullopt;
    return static_cast<uint8_t>(v);
}

} // namespace

// ============================================================
// ExecutableName
// ============================================================

std::string ExecutableName::to_string() const {
    std::ostringstream oss;
    oss << (implementation ? implementation_executable_name(*implementation) : std::string_view("python"));
    if (major) {
        oss << static_cast<unsigned>(*major);
        if (minor) {
            oss << '.' << static_cast<unsigned>(*minor);
            if (patch) oss << '.' << static_cast<unsigned>(*patch);
            if (prerelease) oss << yv::prerelease_kind_str(prerelease->kind) << prerelease->number;
        }
    }
    oss << variant_executable_suffix(variant);
    return oss.str();
}

// ============================================================
// VersionRequest
// ============================================================

VersionRequest VersionRequest::from_components(uint8_t maj, uint8_t min, uint8_t pat,
                                               std::optional<yv::Prerelease> pre,
                                               PythonVariant var) {
    if (pre) return make_major_minor_patch_prerelease(maj, min, pat, *pre, var);
    return make_major_minor_patch(maj, min, pat, var);
}

VersionRequest VersionRequest::from_specifiers(const yv::VersionSpecifiers& specs, PythonVariant var) {
    if (specs.size() == 1) {
        const auto& s = *specs.begin();
        if (s.get_operator() == yv::Operator::Equal) {
            const auto& v = s.get_version();
            const auto& rel = v.release();
            if (rel.size() == 1 && !v.pre()) {
                return make_major(static_cast<uint8_t>(rel[0]), var);
            }
            if (rel.size() == 2) {
                if (v.pre()) return make_major_minor_prerelease(static_cast<uint8_t>(rel[0]),
                                                                static_cast<uint8_t>(rel[1]), *v.pre(), var);
                return make_major_minor(static_cast<uint8_t>(rel[0]), static_cast<uint8_t>(rel[1]), var);
            }
            if (rel.size() >= 3) {
                return from_components(static_cast<uint8_t>(rel[0]), static_cast<uint8_t>(rel[1]),
                                       static_cast<uint8_t>(rel[2]), v.pre(), var);
            }
        }
    }
    return make_range(specs, var);
}

std::variant<VersionRequest, PythonRequestError> VersionRequest::parse(std::string_view s) {
    if (s.empty()) {
        return PythonRequestError(PythonRequestError::Kind::InvalidVersionRequest, "empty string");
    }
    auto low = to_lower_ascii(s);
    if (low == "latest") {
        return PythonRequestError(PythonRequestError::Kind::LatestVersionRequest);
    }
    if (low == "any") return make_any();
    if (low == "default") return make_default();

    // Проверка на PEP 440 спецификаторы диапазона (>=3.10,<3.13 и т.д.)
    if (s.find_first_of("<>=!~") != std::string_view::npos) {
        try {
            auto specs = yv::VersionSpecifiers::parse(s);
            if (!specs.is_empty()) return from_specifiers(specs);
        } catch (const std::exception& e) {
            return PythonRequestError(PythonRequestError::Kind::InvalidVersionRequest, e.what());
        }
    }

    // Отделяем суффикс варианта (+freethreaded, +debug, t, d, td)
    PythonVariant variant = PythonVariant::Default;
    std::string_view base = s;
    if (auto plus = base.find('+'); plus != std::string_view::npos) {
        auto var = parse_python_variant(base.substr(plus + 1));
        if (!var) {
            return PythonRequestError(PythonRequestError::Kind::InvalidVersionRequest,
                                      "unknown variant in `" + std::string(s) + "`");
        }
        variant = *var;
        base = base.substr(0, plus);
    } else if (base.size() >= 2 && std::isdigit(static_cast<unsigned char>(base.front()))) {
        if (base.ends_with("td") || base.ends_with("dt")) {
            variant = PythonVariant::FreethreadedDebug;
            base.remove_suffix(2);
        } else if (base.back() == 't' && !base.ends_with("post")) {
            variant = PythonVariant::Freethreaded;
            base.remove_suffix(1);
        } else if (base.back() == 'd' && base.find("dev") == std::string_view::npos) {
            variant = PythonVariant::Debug;
            base.remove_suffix(1);
        }
    }

    // Проверяем чистые цифры: 3, 3.12, 3.12.4, 3.13.0a1
    if (auto maj = parse_u8(base)) {
        return make_major(*maj, variant);
    }

    auto pv = yv::Version::try_parse(base);
    if (!pv || pv->epoch() != 0 || pv->is_local() || pv->is_post() || pv->is_dev()) {
        return PythonRequestError(PythonRequestError::Kind::InvalidVersionRequest, std::string(s));
    }
    const auto& rel = pv->release();
    if (rel.size() == 1 && !pv->pre()) {
        return make_major(static_cast<uint8_t>(rel[0]), variant);
    }
    if (rel.size() == 2) {
        if (pv->pre()) {
            return make_major_minor_prerelease(static_cast<uint8_t>(rel[0]),
                                               static_cast<uint8_t>(rel[1]), *pv->pre(), variant);
        }
        return make_major_minor(static_cast<uint8_t>(rel[0]), static_cast<uint8_t>(rel[1]), variant);
    }
    if (rel.size() == 3) {
        return from_components(static_cast<uint8_t>(rel[0]), static_cast<uint8_t>(rel[1]),
                               static_cast<uint8_t>(rel[2]), pv->pre(), variant);
    }
    return PythonRequestError(PythonRequestError::Kind::InvalidVersionRequest, std::string(s));
}

std::variant<VersionRequest, PythonRequestError> VersionRequest::from_python_version(
    const PythonVersion& version) {
    return from_components(version.major(), version.minor(),
                           version.patch().value_or(0), version.pre());
}

VersionRequest VersionRequest::only_minor() const {
    if (kind == Kind::MajorMinorPatch || kind == Kind::MajorMinorPrerelease ||
        kind == Kind::MajorMinorPatchPrerelease) {
        return make_major_minor(major, minor, variant);
    }
    return *this;
}

VersionRequest VersionRequest::without_patch() const { return only_minor(); }

std::vector<ExecutableName> VersionRequest::executable_names(
    std::optional<ImplementationName> impl) const {
    std::vector<ExecutableName> out;
    auto push_var = [&](ExecutableName e) {
        if (impl) e.implementation = *impl;
        e.variant = variant;
        out.push_back(std::move(e));
    };
    switch (kind) {
        case Kind::Major:
            push_var(ExecutableName{}.with_major(major));
            break;
        case Kind::MajorMinor:
            push_var(ExecutableName{}.with_major(major).with_minor(minor));
            push_var(ExecutableName{}.with_major(major));
            break;
        case Kind::MajorMinorPatch:
        case Kind::MajorMinorPatchPrerelease:
            push_var(ExecutableName{}.with_major(major).with_minor(minor).with_patch(patch));
            push_var(ExecutableName{}.with_major(major).with_minor(minor));
            push_var(ExecutableName{}.with_major(major));
            break;
        default:
            push_var(ExecutableName{}.with_major(3));
            push_var(ExecutableName{});
            break;
    }
    return out;
}

std::optional<uint8_t> VersionRequest::get_major() const noexcept {
    if (kind >= Kind::Major && kind <= Kind::MajorMinorPatchPrerelease) return major;
    return std::nullopt;
}
std::optional<uint8_t> VersionRequest::get_minor() const noexcept {
    if (kind >= Kind::MajorMinor && kind <= Kind::MajorMinorPatchPrerelease) return minor;
    return std::nullopt;
}
std::optional<uint8_t> VersionRequest::get_patch() const noexcept {
    if (kind == Kind::MajorMinorPatch || kind == Kind::MajorMinorPatchPrerelease) return patch;
    return std::nullopt;
}
std::optional<yv::Prerelease> VersionRequest::get_prerelease() const noexcept { return prerelease; }
std::optional<PythonVariant> VersionRequest::get_variant() const noexcept { return variant; }

bool VersionRequest::has_patch() const noexcept { return get_patch().has_value(); }

bool VersionRequest::allows_prereleases() const {
    if (prerelease.has_value()) return true;
    if (kind == Kind::Range) {
        for (const auto& s : specifiers) {
            if (s.any_prerelease()) return true;
        }
    }
    return false;
}

bool VersionRequest::is_debug() const noexcept { return variant_is_debug(variant); }
bool VersionRequest::is_freethreaded() const noexcept { return variant_is_freethreaded(variant); }

std::optional<std::string> VersionRequest::check_supported() const {
    if (get_major() && *get_major() < 3) {
        return "Python " + to_string() + " is not supported (requires Python >= 3.6)";
    }
    if (get_major() && *get_major() == 3 && get_minor() && *get_minor() < 6) {
        return "Python " + to_string() + " is not supported (requires Python >= 3.6)";
    }
    if (is_freethreaded() && get_major() && *get_major() == 3 && get_minor() && *get_minor() < 13) {
        return "Free-threaded Python requires Python 3.13 or later";
    }
    return std::nullopt;
}

VersionRequest VersionRequest::into_request_for_source(PythonSource source) const {
    if (kind == Kind::Default && source_is_explicit(source)) return make_any();
    return *this;
}

bool VersionRequest::matches_version(const PythonVersion& version) const {
    return matches_major_minor_patch_prerelease(
        version.major(), version.minor(), version.patch().value_or(0), version.pre());
}

bool VersionRequest::matches_major_minor(uint8_t maj, uint8_t min) const {
    switch (kind) {
        case Kind::Default:
        case Kind::Any:
            return true;
        case Kind::Major:
            return major == maj;
        case Kind::MajorMinor:
        case Kind::MajorMinorPatch:
        case Kind::MajorMinorPrerelease:
        case Kind::MajorMinorPatchPrerelease:
            return major == maj && minor == min;
        case Kind::Range:
            return specifiers.contains(yv::Version(std::vector<uint64_t>{maj, min}));
    }
    return false;
}

bool VersionRequest::matches_major_minor_patch_prerelease(
    uint8_t maj, uint8_t min, uint8_t pat, std::optional<yv::Prerelease> pre) const {
    switch (kind) {
        case Kind::Default:
        case Kind::Any:
            return true;
        case Kind::Major:
            return major == maj;
        case Kind::MajorMinor:
            return major == maj && minor == min;
        case Kind::MajorMinorPatch:
            return major == maj && minor == min && patch == pat && !pre.has_value();
        case Kind::MajorMinorPrerelease:
            return major == maj && minor == min && prerelease == pre;
        case Kind::MajorMinorPatchPrerelease:
            return major == maj && minor == min && patch == pat && prerelease == pre;
        case Kind::Range: {
            yv::Version v(std::vector<uint64_t>{maj, min, pat});
            if (pre) v.with_pre(pre);
            return specifiers.contains(v);
        }
    }
    return false;
}

std::optional<yv::Version> VersionRequest::as_pep440_version() const {
    switch (kind) {
        case Kind::Major: return yv::Version(std::vector<uint64_t>{major});
        case Kind::MajorMinor: return yv::Version(std::vector<uint64_t>{major, minor});
        case Kind::MajorMinorPatch: return yv::Version(std::vector<uint64_t>{major, minor, patch});
        case Kind::MajorMinorPrerelease: {
            yv::Version v(std::vector<uint64_t>{major, minor});
            v.with_pre(prerelease);
            return v;
        }
        case Kind::MajorMinorPatchPrerelease: {
            yv::Version v(std::vector<uint64_t>{major, minor, patch});
            v.with_pre(prerelease);
            return v;
        }
        default: return std::nullopt;
    }
}

std::optional<yv::VersionSpecifiers> VersionRequest::as_pep440_specifiers() const {
    switch (kind) {
        case Kind::Default:
        case Kind::Any:
            return yv::VersionSpecifiers::empty();
        case Kind::Major:
            return yv::VersionSpecifiers::parse("==" + std::to_string(major) + ".*");
        case Kind::MajorMinor:
            return yv::VersionSpecifiers::parse("==" + std::to_string(major) + "." + std::to_string(minor) + ".*");
        case Kind::MajorMinorPatch:
        case Kind::MajorMinorPrerelease:
        case Kind::MajorMinorPatchPrerelease:
            return yv::VersionSpecifiers({yv::VersionSpecifier::equals_version(*as_pep440_version())});
        case Kind::Range:
            return specifiers;
    }
    return std::nullopt;
}

std::string VersionRequest::to_string() const {
    std::ostringstream oss;
    switch (kind) {
        case Kind::Default: return "default";
        case Kind::Any:     return "any";
        case Kind::Major:
            oss << static_cast<unsigned>(major) << variant_display_suffix(variant);
            return oss.str();
        case Kind::MajorMinor:
            oss << static_cast<unsigned>(major) << '.' << static_cast<unsigned>(minor)
                << variant_display_suffix(variant);
            return oss.str();
        case Kind::MajorMinorPatch:
            oss << static_cast<unsigned>(major) << '.' << static_cast<unsigned>(minor) << '.'
                << static_cast<unsigned>(patch) << variant_display_suffix(variant);
            return oss.str();
        case Kind::MajorMinorPrerelease:
            oss << static_cast<unsigned>(major) << '.' << static_cast<unsigned>(minor)
                << yv::prerelease_kind_str(prerelease->kind) << prerelease->number
                << variant_display_suffix(variant);
            return oss.str();
        case Kind::MajorMinorPatchPrerelease:
            oss << static_cast<unsigned>(major) << '.' << static_cast<unsigned>(minor) << '.'
                << static_cast<unsigned>(patch)
                << yv::prerelease_kind_str(prerelease->kind) << prerelease->number
                << variant_display_suffix(variant);
            return oss.str();
        case Kind::Range:
            return specifiers.to_string();
    }
    return "default";
}

// ============================================================
// PythonRequest
// ============================================================

PythonRequest PythonRequest::make_any() { PythonRequest r; r.kind_ = Kind::Any; return r; }
PythonRequest PythonRequest::make_version(VersionRequest version) {
    PythonRequest r; r.kind_ = Kind::Version; r.data_ = std::move(version); return r;
}
PythonRequest PythonRequest::make_directory(std::filesystem::path path) {
    PythonRequest r; r.kind_ = Kind::Directory; r.data_ = std::move(path); return r;
}
PythonRequest PythonRequest::make_file(std::filesystem::path path) {
    PythonRequest r; r.kind_ = Kind::File; r.data_ = std::move(path); return r;
}
PythonRequest PythonRequest::make_executable_name(std::string name) {
    PythonRequest r; r.kind_ = Kind::ExecutableName; r.data_ = std::move(name); return r;
}
PythonRequest PythonRequest::make_implementation(ImplementationName impl) {
    PythonRequest r; r.kind_ = Kind::Implementation; r.data_ = impl; return r;
}
PythonRequest PythonRequest::make_implementation_version(ImplementationName impl, VersionRequest version) {
    PythonRequest r; r.kind_ = Kind::ImplementationVersion;
    r.data_ = std::make_pair(impl, std::move(version)); return r;
}
PythonRequest PythonRequest::make_key(PythonDownloadRequest key) {
    PythonRequest r; r.kind_ = Kind::Key; r.data_ = std::move(key); return r;
}

std::optional<PythonRequest> PythonRequest::from_specifiers(const yv::VersionSpecifiers& specifiers) {
    if (specifiers.is_empty()) return std::nullopt;
    return make_version(VersionRequest::from_specifiers(specifiers));
}

PythonRequest PythonRequest::parse(std::string_view value) {
    if (value.empty() || value == "default") return make_default();
    if (value == "any") return make_any();

    // 1. Версия напрямую (`3.12`, `3.13t`, `>=3.10,<3.13`)
    if (auto ver = VersionRequest::parse(value); std::holds_alternative<VersionRequest>(ver)) {
        return make_version(std::get<VersionRequest>(ver));
    }

    // 2. Имя реализации (`cpython`, `pypy`, `graalpy`, `pyodide`)
    if (auto impl = parse_implementation_name(value); std::holds_alternative<ImplementationName>(impl)) {
        return make_implementation(std::get<ImplementationName>(impl));
    }

    // 3. Формат `<impl>@<version>` (например `cpython@3.12.4`, `pypy@3.10`)
    if (auto at = value.find('@'); at != std::string_view::npos) {
        auto impl = parse_implementation_name(value.substr(0, at));
        auto ver = VersionRequest::parse(value.substr(at + 1));
        if (std::holds_alternative<ImplementationName>(impl) &&
            std::holds_alternative<VersionRequest>(ver)) {
            return make_implementation_version(std::get<ImplementationName>(impl),
                                               std::get<VersionRequest>(ver));
        }
    }

    // 4. Формат `pypy3.10` / `cpython3.12` / `python3.12`
    auto low = to_lower_ascii(value);
    for (auto impl : all_implementation_names()) {
        std::string prefix(implementation_long_name(impl));
        if (low.starts_with(prefix) && low.size() > prefix.size() &&
            std::isdigit(static_cast<unsigned char>(low[prefix.size()]))) {
            auto ver = VersionRequest::parse(value.substr(prefix.size()));
            if (std::holds_alternative<VersionRequest>(ver)) {
                return make_implementation_version(impl, std::get<VersionRequest>(ver));
            }
        }
    }

    // 5. Ключ загрузки (`cpython-3.12.8-linux-x86_64-gnu`)
    if (value.find('-') != std::string_view::npos && value.find('/') == std::string_view::npos &&
        value.find('\\') == std::string_view::npos) {
        auto dl = PythonDownloadRequest::parse(value);
        if (std::holds_alternative<PythonDownloadRequest>(dl)) {
            return make_key(std::get<PythonDownloadRequest>(dl));
        }
    }

    // 6. Путь к файлу или каталогу
    std::filesystem::path p(value);
    if (value.find('/') != std::string_view::npos || value.find('\\') != std::string_view::npos ||
        value == "." || value == ".." || std::filesystem::exists(p)) {
        std::error_code ec;
        if (std::filesystem::is_directory(p, ec)) return make_directory(p);
        return make_file(p);
    }

    return make_executable_name(std::string(value));
}

PythonRequest PythonRequest::parse_with_working_directory(
    std::string_view value, const std::filesystem::path& working_directory) {
    auto req = parse(value);
    if (req.kind_ == Kind::File || req.kind_ == Kind::Directory) {
        auto p = req.path();
        if (p.is_relative()) {
            p = working_directory / p;
            std::error_code ec;
            if (std::filesystem::is_directory(p, ec)) return make_directory(p);
            return make_file(p);
        }
    }
    return req;
}

std::variant<std::optional<PythonRequest>, PythonRequestError> PythonRequest::try_from_tool_name(
    std::string_view value) {
    auto low = to_lower_ascii(value);
    if (!low.starts_with("python")) return std::optional<PythonRequest>{std::nullopt};
    auto rest = low.substr(6);
    if (rest.empty()) return std::optional<PythonRequest>{make_default()};
    if (auto ver = VersionRequest::parse(rest); std::holds_alternative<VersionRequest>(ver)) {
        return std::optional<PythonRequest>{make_version(std::get<VersionRequest>(ver))};
    }
    // Формат python311 -> 3.11
    if (rest.size() >= 2 && rest[0] == '3' && is_all_digits(rest)) {
        auto min = parse_u8(rest.substr(1));
        if (min) return std::optional<PythonRequest>{make_version(VersionRequest::make_major_minor(3, *min))};
    }
    return std::optional<PythonRequest>{std::nullopt};
}

bool PythonRequest::includes_patch() const {
    if (kind_ == Kind::Version) return version_request().has_patch();
    if (kind_ == Kind::ImplementationVersion) return implementation_version().second.has_patch();
    if (kind_ == Kind::Key) return key().version && key().version->has_patch();
    return false;
}

bool PythonRequest::includes_prerelease() const { return allows_prereleases(); }

bool PythonRequest::allows_prereleases() const {
    if (kind_ == Kind::Version) return version_request().allows_prereleases();
    if (kind_ == Kind::ImplementationVersion) return implementation_version().second.allows_prereleases();
    if (kind_ == Kind::Key) return key().allows_prereleases();
    return false;
}

bool PythonRequest::allows_debug() const {
    if (kind_ == Kind::Version) return version_request().is_debug();
    if (kind_ == Kind::ImplementationVersion) return implementation_version().second.is_debug();
    if (kind_ == Kind::Key) return key().allows_debug();
    return false;
}

bool PythonRequest::allows_alternative_implementations() const {
    if (kind_ == Kind::Implementation) return implementation() != ImplementationName::CPython;
    if (kind_ == Kind::ImplementationVersion) return implementation_version().first != ImplementationName::CPython;
    if (kind_ == Kind::Key) return key().allows_alternative_implementations();
    return false;
}

bool PythonRequest::is_explicit_system() const noexcept {
    return kind_ == Kind::File || kind_ == Kind::Directory;
}

std::string PythonRequest::to_canonical_string() const {
    switch (kind_) {
        case Kind::Default: return "default";
        case Kind::Any:     return "any";
        case Kind::Version: return version_request().to_string();
        case Kind::Directory:
        case Kind::File:    return path().string();
        case Kind::ExecutableName: return executable_name_value();
        case Kind::Implementation: return std::string(implementation_long_name(implementation()));
        case Kind::ImplementationVersion: {
            const auto& iv = implementation_version();
            return std::string(implementation_long_name(iv.first)) + "@" + iv.second.to_string();
        }
        case Kind::Key: return key().to_string();
    }
    return "default";
}

std::optional<yv::Version> PythonRequest::as_pep440_version() const {
    if (kind_ == Kind::Version) return version_request().as_pep440_version();
    if (kind_ == Kind::ImplementationVersion) return implementation_version().second.as_pep440_version();
    if (kind_ == Kind::Key && key().version) return key().version->as_pep440_version();
    return std::nullopt;
}

std::optional<yv::VersionSpecifiers> PythonRequest::as_version_specifiers() const {
    if (kind_ == Kind::Version) return version_request().as_pep440_specifiers();
    if (kind_ == Kind::ImplementationVersion) return implementation_version().second.as_pep440_specifiers();
    if (kind_ == Kind::Key && key().version) return key().version->as_pep440_specifiers();
    return std::nullopt;
}

bool PythonRequest::intersects_specifiers(const yv::VersionSpecifiers& requires_python) const {
    auto mine = as_version_specifiers();
    if (!mine) return true;
    return mine->is_compatible_with(requires_python);
}

std::string PythonRequest::to_string() const {
    return to_canonical_string();
}

} // namespace yv::python
