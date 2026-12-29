#include "yv/python_types/implementation.hpp"

#include <algorithm>
#include <cctype>

namespace yv::python {

namespace {

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

} // namespace

std::variant<ImplementationName, ImplementationError> parse_implementation_name(std::string_view s) {
    auto low = to_lower_ascii(s);
    if (low == "cpython" || low == "cp") return ImplementationName::CPython;
    if (low == "pypy" || low == "pp") return ImplementationName::PyPy;
    if (low == "graalpy" || low == "gp") return ImplementationName::GraalPy;
    if (low == "pyodide") return ImplementationName::Pyodide;
    return ImplementationError(std::string(s));
}

std::string to_string(ImplementationName impl) {
    return std::string(implementation_long_name(impl));
}

std::strong_ordering compare_implementation(ImplementationName a, ImplementationName b) {
    return static_cast<uint8_t>(a) <=> static_cast<uint8_t>(b);
}

std::string_view implementation_long_name(ImplementationName impl) {
    switch (impl) {
        case ImplementationName::Pyodide: return "pyodide";
        case ImplementationName::GraalPy: return "graalpy";
        case ImplementationName::PyPy:    return "pypy";
        case ImplementationName::CPython: return "cpython";
    }
    return "cpython";
}

std::optional<std::string_view> implementation_short_name(ImplementationName impl) {
    switch (impl) {
        case ImplementationName::CPython: return "cp";
        case ImplementationName::PyPy:    return "pp";
        case ImplementationName::GraalPy: return "gp";
        case ImplementationName::Pyodide: return std::nullopt;
    }
    return std::nullopt;
}

std::string_view implementation_pretty(ImplementationName impl) {
    switch (impl) {
        case ImplementationName::Pyodide: return "Pyodide";
        case ImplementationName::GraalPy: return "GraalPy";
        case ImplementationName::PyPy:    return "PyPy";
        case ImplementationName::CPython: return "CPython";
    }
    return "CPython";
}

std::string_view implementation_executable_name(ImplementationName impl) {
    switch (impl) {
        case ImplementationName::CPython: return "python";
        case ImplementationName::PyPy:    return "pypy";
        case ImplementationName::GraalPy: return "graalpy";
        case ImplementationName::Pyodide: return "python";
    }
    return "python";
}

std::string_view implementation_executable_install_name(ImplementationName impl) {
    switch (impl) {
        case ImplementationName::Pyodide: return "pyodide";
        default: return implementation_executable_name(impl);
    }
}

std::vector<ImplementationName> all_implementation_names() {
    return {
        ImplementationName::CPython,
        ImplementationName::PyPy,
        ImplementationName::GraalPy,
        ImplementationName::Pyodide,
    };
}

std::vector<std::string> implementation_default_executable_names(ImplementationName impl) {
    switch (impl) {
        case ImplementationName::CPython:
            return {"python3", "python"};
        case ImplementationName::PyPy:
            return {"pypy3", "pypy"};
        case ImplementationName::GraalPy:
            return {"graalpy"};
        case ImplementationName::Pyodide:
            return {"pyodide", "python3", "python"};
    }
    return {"python3", "python"};
}

LenientImplementationName LenientImplementationName::parse(std::string_view s) {
    auto res = parse_implementation_name(s);
    if (std::holds_alternative<ImplementationName>(res)) {
        return known(std::get<ImplementationName>(res));
    }
    return unknown(std::string(s));
}

std::string_view LenientImplementationName::long_name() const {
    if (is_known()) return implementation_long_name(known_value());
    return unknown_name();
}

std::string_view LenientImplementationName::pretty() const {
    if (is_known()) return implementation_pretty(known_value());
    return unknown_name();
}

std::string_view LenientImplementationName::executable_install_name() const {
    if (is_known()) return implementation_executable_install_name(known_value());
    return unknown_name();
}

std::string LenientImplementationName::to_string() const {
    if (is_known()) return std::string(implementation_long_name(known_value()));
    return to_lower_ascii(unknown_name());
}

std::variant<ImplementationName, ImplementationError> LenientImplementationName::into_implementation() const {
    if (is_known()) return known_value();
    return ImplementationError(unknown_name());
}

std::strong_ordering LenientImplementationName::operator<=>(const LenientImplementationName& other) const {
    // Совпадает с upstream: Unknown < Known
    if (is_unknown() && other.is_known()) return std::strong_ordering::less;
    if (is_known() && other.is_unknown()) return std::strong_ordering::greater;
    if (is_known()) return compare_implementation(known_value(), other.known_value());
    return unknown_name() <=> other.unknown_name();
}

bool LenientImplementationName::operator==(const LenientImplementationName& other) const {
    return (*this <=> other) == std::strong_ordering::equal;
}

} // namespace yv::python
