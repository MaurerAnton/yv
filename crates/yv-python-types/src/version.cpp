#include "yv/python_types/version.hpp"
#include "yv/static.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace yv::python {

namespace {

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

} // namespace

std::string_view variant_executable_suffix(PythonVariant variant) {
    switch (variant) {
        case PythonVariant::Default:           return "";
        case PythonVariant::Debug:             return "d";
        case PythonVariant::Freethreaded:      return "t";
        case PythonVariant::FreethreadedDebug: return "td";
        case PythonVariant::Gil:               return "";
        case PythonVariant::GilDebug:          return "d";
    }
    return "";
}

std::string_view variant_display_suffix(PythonVariant variant) {
    switch (variant) {
        case PythonVariant::Default:           return "";
        case PythonVariant::Debug:             return "+debug";
        case PythonVariant::Freethreaded:      return "+freethreaded";
        case PythonVariant::FreethreadedDebug: return "+freethreaded+debug";
        case PythonVariant::Gil:               return "+gil";
        case PythonVariant::GilDebug:          return "+gil+debug";
    }
    return "";
}

std::string_view variant_lib_suffix(PythonVariant variant) {
    switch (variant) {
        case PythonVariant::Freethreaded:
        case PythonVariant::FreethreadedDebug:
            return "t";
        default:
            return "";
    }
}

bool variant_is_freethreaded(PythonVariant variant) {
    return variant == PythonVariant::Freethreaded || variant == PythonVariant::FreethreadedDebug;
}

bool variant_is_debug(PythonVariant variant) {
    return variant == PythonVariant::Debug ||
           variant == PythonVariant::FreethreadedDebug ||
           variant == PythonVariant::GilDebug;
}

std::optional<PythonVariant> parse_python_variant(std::string_view s) {
    auto low = to_lower_ascii(s);
    if (low.empty() || low == "default") return PythonVariant::Default;
    if (low == "t" || low == "freethreaded" || low == "+freethreaded") return PythonVariant::Freethreaded;
    if (low == "d" || low == "debug" || low == "+debug") return PythonVariant::Debug;
    if (low == "td" || low == "dt" || low == "freethreaded+debug" || low == "+freethreaded+debug") {
        return PythonVariant::FreethreadedDebug;
    }
    if (low == "gil" || low == "+gil") return PythonVariant::Gil;
    if (low == "gil+debug" || low == "+gil+debug") return PythonVariant::GilDebug;
    return std::nullopt;
}

std::string variant_to_string(PythonVariant variant) {
    switch (variant) {
        case PythonVariant::Default:           return "default";
        case PythonVariant::Debug:             return "debug";
        case PythonVariant::Freethreaded:      return "freethreaded";
        case PythonVariant::FreethreadedDebug: return "freethreaded+debug";
        case PythonVariant::Gil:               return "gil";
        case PythonVariant::GilDebug:          return "gil+debug";
    }
    return "default";
}

// ============================================================
// PythonVersion
// ============================================================

PythonVersion::PythonVersion(yv::Version version)
    : raw_(version.to_string()), version_(std::move(version)) {}

PythonVersion::PythonVersion(std::string raw, yv::Version version)
    : raw_(std::move(raw)), version_(std::move(version)) {}

std::variant<PythonVersion, std::string> PythonVersion::parse(std::string_view s) {
    auto parsed = yv::Version::try_parse(s);
    if (!parsed) {
        return std::string("Invalid Python version `") + std::string(s) + "`";
    }
    return PythonVersion(std::string(s), std::move(*parsed));
}

PythonVersion PythonVersion::from_components(uint8_t major, uint8_t minor, uint8_t patch,
                                             std::optional<yv::Prerelease> prerelease) {
    yv::Version v(std::vector<uint64_t>{major, minor, patch});
    if (prerelease) v.with_pre(prerelease);
    return PythonVersion(v.to_string(), std::move(v));
}

uint8_t PythonVersion::major() const {
    const auto& rel = version_.release();
    return !rel.empty() ? static_cast<uint8_t>(rel[0]) : 0;
}

uint8_t PythonVersion::minor() const {
    const auto& rel = version_.release();
    return rel.size() >= 2 ? static_cast<uint8_t>(rel[1]) : 0;
}

std::optional<uint8_t> PythonVersion::patch() const {
    const auto& rel = version_.release();
    if (rel.size() >= 3) return static_cast<uint8_t>(rel[2]);
    return std::nullopt;
}

yv::Version PythonVersion::python_version() const {
    return yv::Version(std::vector<uint64_t>{major(), minor()});
}

yv::Version PythonVersion::python_full_version() const {
    yv::Version v(std::vector<uint64_t>{major(), minor(), patch().value_or(0)});
    if (version_.pre()) v.with_pre(version_.pre());
    if (version_.post()) v.with_post(version_.post());
    return v;
}

std::string_view python_build_version_variable(ImplementationName implementation) {
    switch (implementation) {
        case ImplementationName::CPython: return yv::statics::EnvVars::UV_PYTHON_CPYTHON_BUILD;
        case ImplementationName::PyPy:    return "UV_PYTHON_PYPY_BUILD";
        case ImplementationName::GraalPy: return "UV_PYTHON_GRAALPY_BUILD";
        case ImplementationName::Pyodide: return "UV_PYTHON_PYODIDE_BUILD";
    }
    return yv::statics::EnvVars::UV_PYTHON_CPYTHON_BUILD;
}

std::variant<std::optional<std::string>, BuildVersionError> python_build_version_from_env(
    ImplementationName implementation) {
    auto var = std::string(python_build_version_variable(implementation));
    const char* raw = std::getenv(var.c_str());
    if (!raw || raw[0] == '\0') return std::optional<std::string>{std::nullopt};
    return std::optional<std::string>{std::string(raw)};
}

std::variant<std::map<ImplementationName, std::string>, BuildVersionError>
python_build_versions_from_env() {
    std::map<ImplementationName, std::string> out;
    for (auto impl : all_implementation_names()) {
        auto res = python_build_version_from_env(impl);
        if (std::holds_alternative<BuildVersionError>(res)) {
            return std::get<BuildVersionError>(res);
        }
        auto val = std::get<std::optional<std::string>>(res);
        if (val) out[impl] = std::move(*val);
    }
    return out;
}

} // namespace yv::python
