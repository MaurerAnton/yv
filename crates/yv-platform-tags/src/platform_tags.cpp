// Реализация типов и разбора тегов совместимости платформ (uv-platform-tags)
#include "yv/platform_tags.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>
#include <unordered_map>

#ifdef __linux__
#include <sys/utsname.h>
#include <unistd.h>
#endif

#ifdef __APPLE__
#include <sys/sysctl.h>
#include <sys/utsname.h>
#endif

#ifdef _WIN32
#include <windows.h>
#endif

namespace yv::tags {

// ============================================================================
// Вспомогательные утилиты разбора
// ============================================================================

namespace {

bool parse_u16_strict(std::string_view sv, uint16_t& out) {
    if (sv.empty()) return false;
    uint32_t val = 0;
    for (unsigned char c : sv) {
        if (c < '0' || c > '9') return false;
        val = val * 10 + static_cast<uint32_t>(c - '0');
        if (val > 65535u) return false;
    }
    out = static_cast<uint16_t>(val);
    return true;
}

bool parse_u8_strict(std::string_view sv, uint8_t& out) {
    if (sv.empty()) return false;
    uint32_t val = 0;
    for (unsigned char c : sv) {
        if (c < '0' || c > '9') return false;
        val = val * 10 + static_cast<uint32_t>(c - '0');
        if (val > 255u) return false;
    }
    out = static_cast<uint8_t>(val);
    return true;
}

bool is_ascii_alnum_underscore(char c) {
    unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) != 0 || c == '_';
}

std::string to_lower_ascii(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

} // namespace

// ============================================================================
// LibcVersion
// ============================================================================

std::variant<LibcVersion, std::string> LibcVersion::parse(std::string_view value) {
    auto dot = value.find('.');
    if (dot == std::string_view::npos) {
        return std::variant<LibcVersion, std::string>(
            std::in_place_type<std::string>,
            "expected a libc version in the form `<major>.<minor>` (e.g., `2.31` or `1.2`)");
    }
    auto major_sv = value.substr(0, dot);
    auto minor_sv = value.substr(dot + 1);
    uint16_t major = 0, minor = 0;
    if (!parse_u16_strict(major_sv, major) || !parse_u16_strict(minor_sv, minor)) {
        return std::variant<LibcVersion, std::string>(
            std::in_place_type<std::string>,
            "expected a libc version in the form `<major>.<minor>` (e.g., `2.31` or `1.2`)");
    }
    return LibcVersion{major, minor};
}

LibcVersion LibcVersion::parse_or_throw(std::string_view value) {
    auto res = parse(value);
    if (auto* ver = std::get_if<LibcVersion>(&res)) {
        return *ver;
    }
    throw std::invalid_argument(std::get<std::string>(res));
}

std::string LibcVersion::to_string() const {
    return std::to_string(major) + "." + std::to_string(minor);
}

// ============================================================================
// CPythonAbiVariants и AbiTag
// ============================================================================

std::optional<uint8_t> CPythonAbiVariants::from_char(char c) {
    switch (c) {
        case 't': return Freethreading;
        case 'u': return WideUnicode;
        case 'd': return Debug;
        case 'm': return Pymalloc;
        default: return std::nullopt;
    }
}

std::string CPythonAbiVariants::to_string() const {
    std::string out;
    if (contains(Freethreading)) out.push_back('t');
    if (contains(Debug)) out.push_back('d');
    if (contains(Pymalloc)) out.push_back('m');
    if (contains(WideUnicode)) out.push_back('u');
    return out;
}

std::optional<std::string> AbiTag::pretty() const {
    switch (kind) {
        case AbiKind::None: return std::nullopt;
        case AbiKind::Abi3: return std::nullopt;
        case AbiKind::Abi3T: return std::string("stable ABI for free-threaded CPython");
        case AbiKind::CPython: {
            const bool free_threaded = variant.contains(CPythonAbiVariants::Freethreading);
            const auto py = python_version.value_or(std::make_pair<uint8_t, uint8_t>(0, 0));
            std::string s = free_threaded ? "free-threaded CPython " : "CPython ";
            s += std::to_string(py.first) + "." + std::to_string(py.second);
            return s;
        }
        case AbiKind::PyPy:
            return "PyPy " + std::to_string(implementation_version.first) + "." +
                   std::to_string(implementation_version.second);
        case AbiKind::GraalPy:
            return "GraalPy " + std::to_string(implementation_version.first) + "." +
                   std::to_string(implementation_version.second);
        case AbiKind::Pyston:
            return std::string("Pyston");
    }
    return std::nullopt;
}

std::string AbiTag::to_string() const {
    switch (kind) {
        case AbiKind::None: return "none";
        case AbiKind::Abi3: return "abi3";
        case AbiKind::Abi3T: return "abi3t";
        case AbiKind::CPython: {
            const auto py = python_version.value_or(std::make_pair<uint8_t, uint8_t>(0, 0));
            return "cp" + std::to_string(py.first) + std::to_string(py.second) + variant.to_string();
        }
        case AbiKind::PyPy: {
            if (python_version) {
                return "pypy" + std::to_string(python_version->first) +
                       std::to_string(python_version->second) + "_pp" +
                       std::to_string(implementation_version.first) +
                       std::to_string(implementation_version.second);
            }
            return "pypy_" + std::to_string(implementation_version.first) +
                   std::to_string(implementation_version.second);
        }
        case AbiKind::GraalPy: {
            const auto py = python_version.value_or(std::make_pair<uint8_t, uint8_t>(0, 0));
            return "graalpy" + std::to_string(implementation_version.first) +
                   std::to_string(implementation_version.second) + "_" +
                   std::to_string(py.first) + std::to_string(py.second) + "_native";
        }
        case AbiKind::Pyston:
            return "pyston_" + std::to_string(implementation_version.first) +
                   std::to_string(implementation_version.second) + "_x86_64_linux_gnu";
    }
    return "";
}

std::variant<AbiTag, std::string> AbiTag::parse(std::string_view s) {
    if (s == "none") return AbiTag::none();
    if (s == "abi3") return AbiTag::abi3();
    if (s == "abi3t") return AbiTag::abi3t();

    auto parse_py = [&](std::string_view v, const char* impl) -> std::variant<std::pair<uint8_t, uint8_t>, std::string> {
        if (v.empty()) {
            return std::string("Missing major version in ") + impl + " ABI tag: " + std::string(s);
        }
        if (v[0] < '0' || v[0] > '9') {
            return std::string("Invalid major version in ") + impl + " ABI tag: " + std::string(s);
        }
        uint8_t major = static_cast<uint8_t>(v[0] - '0');
        auto rest = v.substr(1);
        if (rest.empty()) {
            return std::string("Missing minor version in ") + impl + " ABI tag: " + std::string(s);
        }
        uint8_t minor = 0;
        if (!parse_u8_strict(rest, minor)) {
            return std::string("Invalid minor version in ") + impl + " ABI tag: " + std::string(s);
        }
        return std::make_pair(major, minor);
    };

    auto parse_impl = [&](std::string_view v, const char* impl) -> std::variant<std::pair<uint8_t, uint8_t>, std::string> {
        if (v.empty()) {
            return std::string("Missing implementation major version in ") + impl + " ABI tag: " + std::string(s);
        }
        if (v[0] < '0' || v[0] > '9') {
            return std::string("Invalid implementation major version in ") + impl + " ABI tag: " + std::string(s);
        }
        uint8_t major = static_cast<uint8_t>(v[0] - '0');
        auto rest = v.substr(1);
        if (rest.empty()) {
            return std::string("Missing implementation minor version in ") + impl + " ABI tag: " + std::string(s);
        }
        uint8_t minor = 0;
        if (!parse_u8_strict(rest, minor)) {
            return std::string("Invalid implementation minor version in ") + impl + " ABI tag: " + std::string(s);
        }
        return std::make_pair(major, minor);
    };

    if (s.substr(0, 2) == "cp") {
        auto cp = s.substr(2);
        size_t version_end = 0;
        while (version_end < cp.size() &&
               cp[version_end] >= '0' && cp[version_end] <= '9') {
            ++version_end;
        }
        auto py_res = parse_py(cp.substr(0, version_end), "CPython");
        if (auto* err = std::get_if<std::string>(&py_res)) {
            return std::variant<AbiTag, std::string>(std::in_place_type<std::string>, *err);
        }
        auto [maj, min] = std::get<std::pair<uint8_t, uint8_t>>(py_res);
        CPythonAbiVariants variant{0};
        auto suffixes = cp.substr(version_end);
        for (char ch : suffixes) {
            auto flag = CPythonAbiVariants::from_char(ch);
            if (!flag) {
                return std::string("Unknown suffix `") + ch + "` in CPython ABI tag: " + std::string(s);
            }
            if (variant.contains(*flag)) {
                return std::string("Duplicate suffix `") + ch + "` in CPython ABI tag: " + std::string(s);
            }
            variant.insert(*flag);
        }
        return AbiTag::cpython(maj, min, variant);
    }

    if (s.substr(0, 4) == "pypy") {
        auto rest = s.substr(4);
        if (!rest.empty() && rest[0] == '_') {
            auto impl_res = parse_impl(rest.substr(1), "PyPy");
            if (auto* err = std::get_if<std::string>(&impl_res)) {
                return std::variant<AbiTag, std::string>(std::in_place_type<std::string>, *err);
            }
            return AbiTag::pypy(std::nullopt, std::get<std::pair<uint8_t, uint8_t>>(impl_res));
        } else {
            auto us = rest.find('_');
            if (us == std::string_view::npos) {
                return "Invalid PyPy ABI tag format: " + std::string(s);
            }
            auto vers = rest.substr(0, us);
            auto right = rest.substr(us + 1);
            auto py_res = parse_py(vers, "PyPy");
            if (auto* err = std::get_if<std::string>(&py_res)) {
                return std::variant<AbiTag, std::string>(std::in_place_type<std::string>, *err);
            }
            if (right.substr(0, 2) != "pp") {
                return "Invalid PyPy ABI tag format: " + std::string(s);
            }
            auto impl_res = parse_impl(right.substr(2), "PyPy");
            if (auto* err = std::get_if<std::string>(&impl_res)) {
                return std::variant<AbiTag, std::string>(std::in_place_type<std::string>, *err);
            }
            return AbiTag::pypy(std::get<std::pair<uint8_t, uint8_t>>(py_res),
                                std::get<std::pair<uint8_t, uint8_t>>(impl_res));
        }
    }

    if (s.substr(0, 7) == "graalpy") {
        auto rest = s.substr(7);
        auto u1 = rest.find('_');
        if (u1 == std::string_view::npos) {
            return "Invalid GraalPy ABI tag format: " + std::string(s);
        }
        auto impl_str = rest.substr(0, u1);
        auto after1 = rest.substr(u1 + 1);
        auto u2 = after1.find('_');
        if (u2 == std::string_view::npos) {
            return "Invalid GraalPy ABI tag format: " + std::string(s);
        }
        auto py_str = after1.substr(0, u2);
        auto suffix = after1.substr(u2 + 1);
        auto impl_res = parse_impl(impl_str, "GraalPy");
        if (auto* err = std::get_if<std::string>(&impl_res)) {
            return std::variant<AbiTag, std::string>(std::in_place_type<std::string>, *err);
        }
        if (suffix != "native") {
            return "Invalid GraalPy ABI tag format: " + std::string(s);
        }
        auto py_res = parse_py(py_str, "GraalPy");
        if (auto* err = std::get_if<std::string>(&py_res)) {
            return std::variant<AbiTag, std::string>(std::in_place_type<std::string>, *err);
        }
        return AbiTag::graalpy(std::get<std::pair<uint8_t, uint8_t>>(py_res),
                               std::get<std::pair<uint8_t, uint8_t>>(impl_res));
    }

    if (s.substr(0, 6) == "pyston") {
        auto rest = s.substr(6);
        if (rest.empty() || rest[0] != '_') {
            return "Invalid Pyston ABI tag format: " + std::string(s);
        }
        rest.remove_prefix(1);
        if (rest.size() < 17 || rest.substr(rest.size() - 17) != "_x86_64_linux_gnu") {
            return "Invalid Pyston ABI tag format: " + std::string(s);
        }
        auto ver_str = rest.substr(0, rest.size() - 17);
        auto impl_res = parse_impl(ver_str, "Pyston");
        if (auto* err = std::get_if<std::string>(&impl_res)) {
            return std::variant<AbiTag, std::string>(std::in_place_type<std::string>, *err);
        }
        return AbiTag::pyston(std::get<std::pair<uint8_t, uint8_t>>(impl_res));
    }

    return "Unknown ABI tag format: " + std::string(s);
}

AbiTag AbiTag::parse_or_throw(std::string_view s) {
    auto res = parse(s);
    if (auto* tag = std::get_if<AbiTag>(&res)) return *tag;
    throw std::invalid_argument(std::get<std::string>(res));
}

// ============================================================================
// LanguageTag
// ============================================================================

std::optional<std::string> LanguageTag::pretty() const {
    switch (kind) {
        case LanguageKind::None: return std::nullopt;
        case LanguageKind::Python:
            if (minor) return "Python " + std::to_string(major) + "." + std::to_string(*minor);
            return "Python " + std::to_string(major);
        case LanguageKind::CPython:
            return "CPython " + std::to_string(major) + "." + std::to_string(minor.value_or(0));
        case LanguageKind::PyPy:
            return "PyPy " + std::to_string(major) + "." + std::to_string(minor.value_or(0));
        case LanguageKind::GraalPy:
            return "GraalPy " + std::to_string(major) + "." + std::to_string(minor.value_or(0));
        case LanguageKind::Pyston:
            return "Pyston " + std::to_string(major) + "." + std::to_string(minor.value_or(0));
        case LanguageKind::CPythonMajor:
            return "CPython " + std::to_string(major);
    }
    return std::nullopt;
}

std::string LanguageTag::to_string() const {
    switch (kind) {
        case LanguageKind::None: return "none";
        case LanguageKind::Python:
            if (minor) return "py" + std::to_string(major) + std::to_string(*minor);
            return "py" + std::to_string(major);
        case LanguageKind::CPython:
            return "cp" + std::to_string(major) + std::to_string(minor.value_or(0));
        case LanguageKind::PyPy:
            return "pp" + std::to_string(major) + std::to_string(minor.value_or(0));
        case LanguageKind::GraalPy:
            return "graalpy" + std::to_string(major) + std::to_string(minor.value_or(0));
        case LanguageKind::Pyston:
            return "pyston" + std::to_string(major) + std::to_string(minor.value_or(0));
        case LanguageKind::CPythonMajor:
            return "cp" + std::to_string(major);
    }
    return "";
}

std::variant<LanguageTag, std::string> LanguageTag::parse(std::string_view s) {
    if (s == "none") return LanguageTag::none();

    auto parse_py_ver = [&](std::string_view v, const char* impl) -> std::variant<std::pair<uint8_t, uint8_t>, std::string> {
        if (v.empty()) {
            return std::string("Missing major version in ") + impl + " language tag: " + std::string(s);
        }
        if (v[0] < '0' || v[0] > '9') {
            return std::string("Invalid major version in ") + impl + " language tag: " + std::string(s);
        }
        uint8_t maj = static_cast<uint8_t>(v[0] - '0');
        auto rest = v.substr(1);
        if (rest.empty()) {
            return std::string("Missing minor version in ") + impl + " language tag: " + std::string(s);
        }
        uint8_t min = 0;
        if (!parse_u8_strict(rest, min)) {
            return std::string("Invalid minor version in ") + impl + " language tag: " + std::string(s);
        }
        return std::make_pair(maj, min);
    };

    if (s.substr(0, 2) == "py") {
        auto py = s.substr(2);
        if (py.empty()) {
            return "Missing major version in Python language tag: " + std::string(s);
        }
        if (py.size() == 1) {
            if (py[0] < '0' || py[0] > '9') {
                return "Invalid major version in Python language tag: " + std::string(s);
            }
            return LanguageTag::python(static_cast<uint8_t>(py[0] - '0'), std::nullopt);
        }
        if (py.size() == 2 || py.size() == 3) {
            auto r = parse_py_ver(py, "Python");
            if (auto* err = std::get_if<std::string>(&r)) {
                return std::variant<LanguageTag, std::string>(std::in_place_type<std::string>, *err);
            }
            auto [maj, min] = std::get<std::pair<uint8_t, uint8_t>>(r);
            return LanguageTag::python(maj, min);
        }
        if (py.substr(0, 4) == "ston") {
            auto r = parse_py_ver(py.substr(4), "Pyston");
            if (auto* err = std::get_if<std::string>(&r)) {
                return std::variant<LanguageTag, std::string>(std::in_place_type<std::string>, *err);
            }
            auto [maj, min] = std::get<std::pair<uint8_t, uint8_t>>(r);
            return LanguageTag::pyston(maj, min);
        }
        return "Unknown language tag format: " + std::string(s);
    }

    if (s.substr(0, 2) == "cp") {
        auto cp = s.substr(2);
        if (cp.empty()) {
            return "Missing major version in CPython language tag: " + std::string(s);
        }
        if (cp.size() == 1) {
            if (cp[0] < '0' || cp[0] > '9') {
                return "Invalid major version in CPython language tag: " + std::string(s);
            }
            return LanguageTag::cpython_major(static_cast<uint8_t>(cp[0] - '0'));
        }
        if (cp.size() == 2 || cp.size() == 3) {
            auto r = parse_py_ver(cp, "CPython");
            if (auto* err = std::get_if<std::string>(&r)) {
                return std::variant<LanguageTag, std::string>(std::in_place_type<std::string>, *err);
            }
            auto [maj, min] = std::get<std::pair<uint8_t, uint8_t>>(r);
            return LanguageTag::cpython(maj, min);
        }
        return "Unknown language tag format: " + std::string(s);
    }

    if (s.substr(0, 2) == "pp") {
        auto r = parse_py_ver(s.substr(2), "PyPy");
        if (auto* err = std::get_if<std::string>(&r)) {
            return std::variant<LanguageTag, std::string>(std::in_place_type<std::string>, *err);
        }
        auto [maj, min] = std::get<std::pair<uint8_t, uint8_t>>(r);
        return LanguageTag::pypy(maj, min);
    }

    if (s.substr(0, 7) == "graalpy") {
        auto r = parse_py_ver(s.substr(7), "GraalPy");
        if (auto* err = std::get_if<std::string>(&r)) {
            return std::variant<LanguageTag, std::string>(std::in_place_type<std::string>, *err);
        }
        auto [maj, min] = std::get<std::pair<uint8_t, uint8_t>>(r);
        return LanguageTag::graalpy(maj, min);
    }

    return "Unknown language tag format: " + std::string(s);
}

LanguageTag LanguageTag::parse_or_throw(std::string_view s) {
    auto res = parse(s);
    if (auto* tag = std::get_if<LanguageTag>(&res)) return *tag;
    throw std::invalid_argument(std::get<std::string>(res));
}

// ============================================================================
// Arch
// ============================================================================

std::string_view arch_name(Arch arch) {
    switch (arch) {
        case Arch::Aarch64: return "aarch64";
        case Arch::Armv5TEL: return "armv5tel";
        case Arch::Armv6L: return "armv6l";
        case Arch::Armv7L: return "armv7l";
        case Arch::Powerpc64Le: return "ppc64le";
        case Arch::Powerpc64: return "ppc64";
        case Arch::Powerpc: return "ppc";
        case Arch::X86: return "i686";
        case Arch::X86_64: return "x86_64";
        case Arch::S390X: return "s390x";
        case Arch::LoongArch64: return "loongarch64";
        case Arch::Riscv64: return "riscv64";
        case Arch::Wasm32: return "wasm32";
    }
    return "";
}

const char* to_string(Arch arch) {
    return arch_name(arch).data();
}

std::string_view arch_machine(Arch arch) {
    switch (arch) {
        case Arch::Aarch64: return "arm64";
        case Arch::Armv5TEL:
        case Arch::Armv6L:
        case Arch::Armv7L: return "arm";
        case Arch::Powerpc:
        case Arch::Powerpc64Le:
        case Arch::Powerpc64: return "powerpc";
        case Arch::X86: return "i386";
        case Arch::X86_64: return "amd64";
        case Arch::Riscv64: return "riscv";
        case Arch::Wasm32: return "wasm32";
        case Arch::S390X: return "s390x";
        case Arch::LoongArch64: return "loongarch64";
    }
    return "";
}

std::optional<uint16_t> minimum_manylinux_minor(Arch arch) {
    switch (arch) {
        case Arch::Aarch64:
        case Arch::Armv7L:
        case Arch::Powerpc64:
        case Arch::Powerpc64Le:
        case Arch::S390X:
            return uint16_t{17};
        case Arch::X86:
        case Arch::X86_64:
            return uint16_t{5};
        case Arch::Riscv64:
            return uint16_t{31};
        case Arch::LoongArch64:
            return uint16_t{36};
        case Arch::Powerpc:
        case Arch::Armv5TEL:
        case Arch::Armv6L:
        case Arch::Wasm32:
            return std::nullopt;
    }
    return std::nullopt;
}

std::variant<Arch, std::string> parse_arch(std::string_view s) {
    if (s == "aarch64") return Arch::Aarch64;
    if (s == "armv5tel") return Arch::Armv5TEL;
    if (s == "armv6l") return Arch::Armv6L;
    if (s == "armv7l" || s == "armv8l") return Arch::Armv7L;
    if (s == "ppc64le") return Arch::Powerpc64Le;
    if (s == "ppc64") return Arch::Powerpc64;
    if (s == "ppc") return Arch::Powerpc;
    if (s == "i686" || s == "i386" || s == "x86") return Arch::X86;
    if (s == "x86_64" || s == "amd64") return Arch::X86_64;
    if (s == "s390x") return Arch::S390X;
    if (s == "loongarch64") return Arch::LoongArch64;
    if (s == "riscv64") return Arch::Riscv64;
    if (s == "wasm32") return Arch::Wasm32;
    return "Unknown architecture: " + std::string(s);
}

// ============================================================================
// ReleaseArch, BinaryFormat, AndroidAbi, IosMultiarch
// ============================================================================

std::variant<ReleaseArch, std::string> ReleaseArch::parse(std::string_view s) {
    if (s.empty()) {
        return std::variant<ReleaseArch, std::string>(
            std::in_place_type<std::string>,
            "release and architecture must contain only ASCII letters, digits, and underscores");
    }
    for (unsigned char c : s) {
        if (!(std::isalnum(c) || c == '_')) {
            return std::variant<ReleaseArch, std::string>(
                std::in_place_type<std::string>,
                "release and architecture must contain only ASCII letters, digits, and underscores");
        }
    }
    return ReleaseArch(to_lower_ascii(s));
}

std::string_view binary_format_name(BinaryFormat fmt) {
    switch (fmt) {
        case BinaryFormat::Arm64: return "arm64";
        case BinaryFormat::Fat: return "fat";
        case BinaryFormat::Fat32: return "fat32";
        case BinaryFormat::Fat64: return "fat64";
        case BinaryFormat::I386: return "i386";
        case BinaryFormat::Intel: return "intel";
        case BinaryFormat::Ppc: return "ppc";
        case BinaryFormat::Ppc64: return "ppc64";
        case BinaryFormat::Universal: return "universal";
        case BinaryFormat::Universal2: return "universal2";
        case BinaryFormat::X86_64: return "x86_64";
    }
    return "";
}

std::variant<BinaryFormat, std::string> parse_binary_format(std::string_view s) {
    if (s == "arm64") return BinaryFormat::Arm64;
    if (s == "fat") return BinaryFormat::Fat;
    if (s == "fat32") return BinaryFormat::Fat32;
    if (s == "fat64") return BinaryFormat::Fat64;
    if (s == "i386") return BinaryFormat::I386;
    if (s == "intel") return BinaryFormat::Intel;
    if (s == "ppc") return BinaryFormat::Ppc;
    if (s == "ppc64") return BinaryFormat::Ppc64;
    if (s == "universal") return BinaryFormat::Universal;
    if (s == "universal2") return BinaryFormat::Universal2;
    if (s == "x86_64") return BinaryFormat::X86_64;
    return "Invalid binary format: " + std::string(s);
}

std::span<const BinaryFormat> binary_formats_for_arch(Arch arch) {
    static constexpr BinaryFormat kAarch64[] = {BinaryFormat::Arm64, BinaryFormat::Universal2};
    static constexpr BinaryFormat kPpc64[] = {BinaryFormat::Ppc64, BinaryFormat::Fat64, BinaryFormat::Universal};
    static constexpr BinaryFormat kPpc[] = {BinaryFormat::Ppc, BinaryFormat::Fat32, BinaryFormat::Fat, BinaryFormat::Universal};
    static constexpr BinaryFormat kX86[] = {
        BinaryFormat::I386, BinaryFormat::Intel, BinaryFormat::Fat32, BinaryFormat::Fat, BinaryFormat::Universal};
    static constexpr BinaryFormat kX86_64[] = {
        BinaryFormat::X86_64, BinaryFormat::Intel, BinaryFormat::Fat64,
        BinaryFormat::Fat32, BinaryFormat::Universal2, BinaryFormat::Universal};
    switch (arch) {
        case Arch::Aarch64: return kAarch64;
        case Arch::Powerpc64: return kPpc64;
        case Arch::Powerpc: return kPpc;
        case Arch::X86: return kX86;
        case Arch::X86_64: return kX86_64;
        default: return kX86_64;
    }
}

std::span<const BinaryFormat> platform_machines_for_format(BinaryFormat fmt) {
    static constexpr BinaryFormat kArm64[] = {BinaryFormat::Arm64};
    static constexpr BinaryFormat kFat[] = {BinaryFormat::X86_64, BinaryFormat::Ppc};
    static constexpr BinaryFormat kFat32[] = {BinaryFormat::X86_64, BinaryFormat::I386, BinaryFormat::Ppc, BinaryFormat::Ppc64};
    static constexpr BinaryFormat kFat64[] = {BinaryFormat::X86_64, BinaryFormat::Ppc64};
    static constexpr BinaryFormat kI386[] = {BinaryFormat::I386};
    static constexpr BinaryFormat kIntel[] = {BinaryFormat::X86_64, BinaryFormat::I386};
    static constexpr BinaryFormat kPpc[] = {BinaryFormat::Ppc};
    static constexpr BinaryFormat kPpc64[] = {BinaryFormat::Ppc64};
    static constexpr BinaryFormat kUniversal[] = {
        BinaryFormat::X86_64, BinaryFormat::I386, BinaryFormat::Ppc64, BinaryFormat::Ppc, BinaryFormat::Intel};
    static constexpr BinaryFormat kUniversal2[] = {BinaryFormat::X86_64, BinaryFormat::Arm64};
    static constexpr BinaryFormat kX86_64[] = {BinaryFormat::X86_64};
    switch (fmt) {
        case BinaryFormat::Arm64: return kArm64;
        case BinaryFormat::Fat: return kFat;
        case BinaryFormat::Fat32: return kFat32;
        case BinaryFormat::Fat64: return kFat64;
        case BinaryFormat::I386: return kI386;
        case BinaryFormat::Intel: return kIntel;
        case BinaryFormat::Ppc: return kPpc;
        case BinaryFormat::Ppc64: return kPpc64;
        case BinaryFormat::Universal: return kUniversal;
        case BinaryFormat::Universal2: return kUniversal2;
        case BinaryFormat::X86_64: return kX86_64;
    }
    return kX86_64;
}

std::string_view android_abi_name(AndroidAbi abi) {
    switch (abi) {
        case AndroidAbi::ArmeabiV7a: return "armeabi_v7a";
        case AndroidAbi::Arm64V8a: return "arm64_v8a";
        case AndroidAbi::X86: return "x86";
        case AndroidAbi::X86_64: return "x86_64";
    }
    return "";
}

std::variant<AndroidAbi, std::string> parse_android_abi(std::string_view s) {
    if (s == "armeabi_v7a") return AndroidAbi::ArmeabiV7a;
    if (s == "arm64_v8a") return AndroidAbi::Arm64V8a;
    if (s == "x86") return AndroidAbi::X86;
    if (s == "x86_64") return AndroidAbi::X86_64;
    return "Invalid Android arch format: " + std::string(s);
}

std::variant<AndroidAbi, std::string> android_abi_from_arch(Arch arch) {
    switch (arch) {
        case Arch::Aarch64: return AndroidAbi::Arm64V8a;
        case Arch::Armv7L: return AndroidAbi::ArmeabiV7a;
        case Arch::X86: return AndroidAbi::X86;
        case Arch::X86_64: return AndroidAbi::X86_64;
        default: return "Invalid Android architecture: " + std::string(arch_name(arch));
    }
}

Arch android_abi_arch(AndroidAbi abi) {
    switch (abi) {
        case AndroidAbi::ArmeabiV7a: return Arch::Armv7L;
        case AndroidAbi::Arm64V8a: return Arch::Aarch64;
        case AndroidAbi::X86: return Arch::X86;
        case AndroidAbi::X86_64: return Arch::X86_64;
    }
    return Arch::X86_64;
}

std::string_view ios_multiarch_name(IosMultiarch m) {
    switch (m) {
        case IosMultiarch::Arm64Device: return "arm64_iphoneos";
        case IosMultiarch::Arm64Simulator: return "arm64_iphonesimulator";
        case IosMultiarch::X86_64Simulator: return "x86_64_iphonesimulator";
    }
    return "";
}

std::variant<IosMultiarch, std::string> parse_ios_multiarch(std::string_view s) {
    if (s == "arm64_iphoneos") return IosMultiarch::Arm64Device;
    if (s == "arm64_iphonesimulator") return IosMultiarch::Arm64Simulator;
    if (s == "x86_64_iphonesimulator") return IosMultiarch::X86_64Simulator;
    return "Invalid multiarch format: " + std::string(s);
}

std::variant<IosMultiarch, std::string> ios_multiarch_from_arch(Arch arch, bool simulator) {
    if (simulator) {
        if (arch == Arch::Aarch64) return IosMultiarch::Arm64Simulator;
        if (arch == Arch::X86_64) return IosMultiarch::X86_64Simulator;
        return "Invalid iOS simulator architecture: " + std::string(arch_name(arch));
    }
    if (arch == Arch::Aarch64) return IosMultiarch::Arm64Device;
    return "Invalid iOS device architecture: " + std::string(arch_name(arch));
}

// ============================================================================
// Os
// ============================================================================

namespace {

Os detect_os_current() {
#if defined(__ANDROID__)
    return Os::android(static_cast<uint16_t>(__ANDROID_API__));
#elif defined(__linux__)
    // Определяем версию libc текущего процесса
    // Проверяем переменную окружения UV_LIBC
    std::string glibc_ver_str;
#if defined(__GLIBC__)
    glibc_ver_str = std::to_string(__GLIBC__) + "." + std::to_string(__GLIBC_MINOR__);
#endif
    if (!glibc_ver_str.empty()) {
        auto parsed = LibcVersion::parse(glibc_ver_str);
        if (auto* v = std::get_if<LibcVersion>(&parsed)) {
            return Os::manylinux(v->major, v->minor);
        }
    }
    return Os::manylinux(2, 17);
#elif defined(__APPLE__)
#if TARGET_OS_IPHONE
    return Os::ios(17, 0, TARGET_IPHONE_SIMULATOR != 0);
#else
    int ver_major = 14, ver_minor = 0;
    size_t size = sizeof(int);
    if (sysctlbyname("kern.osproductversion", nullptr, &size, nullptr, 0) == 0 && size > 0) {
        std::string buf(size, '\0');
        if (sysctlbyname("kern.osproductversion", buf.data(), &size, nullptr, 0) == 0) {
            auto dot = buf.find('.');
            uint16_t mj = 14, mn = 0;
            if (dot != std::string::npos) {
                parse_u16_strict(std::string_view(buf).substr(0, dot), mj);
                auto rest = std::string_view(buf).substr(dot + 1);
                auto dot2 = rest.find('.');
                if (dot2 != std::string_view::npos) rest = rest.substr(0, dot2);
                parse_u16_strict(rest, mn);
            }
            ver_major = mj;
            ver_minor = mn;
        }
    }
    return Os::macos(static_cast<uint16_t>(ver_major), static_cast<uint16_t>(ver_minor));
#endif
#elif defined(_WIN32)
    return Os::windows();
#elif defined(__FreeBSD__)
    struct utsname u{};
    if (uname(&u) == 0) return Os::free_bsd(u.release);
    return Os::free_bsd("14.0");
#elif defined(__NetBSD__)
    struct utsname u{};
    if (uname(&u) == 0) return Os::net_bsd(u.release);
    return Os::net_bsd("10.0");
#elif defined(__OpenBSD__)
    struct utsname u{};
    if (uname(&u) == 0) return Os::open_bsd(u.release);
    return Os::open_bsd("7.5");
#elif defined(__DragonFly__)
    struct utsname u{};
    if (uname(&u) == 0) return Os::dragonfly(u.release);
    return Os::dragonfly("6.4");
#elif defined(__HAIKU__)
    return Os::haiku("1");
#else
    return Os::manylinux(2, 17);
#endif
}

Arch detect_arch_current() {
#if defined(__x86_64__) || defined(_M_X64)
    return Arch::X86_64;
#elif defined(__i386__) || defined(_M_IX86)
    return Arch::X86;
#elif defined(__aarch64__) || defined(_M_ARM64)
    return Arch::Aarch64;
#elif defined(__arm__) || defined(_M_ARM)
    return Arch::Armv7L;
#elif defined(__powerpc64__)
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    return Arch::Powerpc64Le;
#else
    return Arch::Powerpc64;
#endif
#elif defined(__powerpc__)
    return Arch::Powerpc;
#elif defined(__s390x__)
    return Arch::S390X;
#elif defined(__riscv) && (__riscv_xlen == 64)
    return Arch::Riscv64;
#elif defined(__loongarch64)
    return Arch::LoongArch64;
#elif defined(__wasm32__)
    return Arch::Wasm32;
#else
    return Arch::X86_64;
#endif
}

} // namespace

Os Os::current() {
    return detect_os_current();
}

std::string Os::to_string() const {
    switch (kind) {
        case Kind::Manylinux: return "manylinux";
        case Kind::Musllinux: return "musllinux";
        case Kind::Windows: return "windows";
        case Kind::Macos: return "macos";
        case Kind::FreeBsd: return "freebsd";
        case Kind::NetBsd: return "netbsd";
        case Kind::OpenBsd: return "openbsd";
        case Kind::Dragonfly: return "dragonfly";
        case Kind::Illumos: return "illumos";
        case Kind::Haiku: return "haiku";
        case Kind::Android: return "android";
        case Kind::Pyodide: return "pyodide";
        case Kind::PyEmscripten: return "pyemscripten";
        case Kind::Ios: return "ios";
    }
    return "";
}

// ============================================================================
// Platform
// ============================================================================

Platform Platform::current() {
    return Platform(Os::current(), detect_arch_current(), std::nullopt);
}

std::string Platform::pretty() const {
    std::string os_str;
    switch (os_value.kind) {
        case Os::Kind::Manylinux:
        case Os::Kind::Musllinux: os_str = "Linux"; break;
        case Os::Kind::Windows: os_str = "Windows"; break;
        case Os::Kind::Pyodide: os_str = "Pyodide"; break;
        case Os::Kind::PyEmscripten: os_str = "Emscripten"; break;
        case Os::Kind::Macos: os_str = "macOS"; break;
        case Os::Kind::FreeBsd: os_str = "FreeBSD"; break;
        case Os::Kind::NetBsd: os_str = "NetBSD"; break;
        case Os::Kind::OpenBsd: os_str = "OpenBSD"; break;
        case Os::Kind::Dragonfly: os_str = "DragonFly"; break;
        case Os::Kind::Illumos: os_str = "Illumos"; break;
        case Os::Kind::Haiku: os_str = "Haiku"; break;
        case Os::Kind::Android: os_str = "Android"; break;
        case Os::Kind::Ios: os_str = "iOS"; break;
    }
    return os_str + " " + std::string(arch_name(arch_value));
}

// ============================================================================
// PlatformTag
// ============================================================================

std::optional<std::string_view> PlatformTag::pretty() const {
    switch (kind) {
        case PlatformTagKind::Any: return std::nullopt;
        case PlatformTagKind::Manylinux:
        case PlatformTagKind::Manylinux1:
        case PlatformTagKind::Manylinux2010:
        case PlatformTagKind::Manylinux2014:
        case PlatformTagKind::Linux:
        case PlatformTagKind::Musllinux: return "Linux";
        case PlatformTagKind::Macos: return "macOS";
        case PlatformTagKind::Win32:
        case PlatformTagKind::WinAmd64:
        case PlatformTagKind::WinArm64:
        case PlatformTagKind::WinIa64: return "Windows";
        case PlatformTagKind::Android: return "Android";
        case PlatformTagKind::FreeBsd: return "FreeBSD";
        case PlatformTagKind::NetBsd: return "NetBSD";
        case PlatformTagKind::OpenBsd: return "OpenBSD";
        case PlatformTagKind::Dragonfly: return "DragonFly";
        case PlatformTagKind::Haiku: return "Haiku";
        case PlatformTagKind::Illumos: return "Illumos";
        case PlatformTagKind::Solaris: return "Solaris";
        case PlatformTagKind::Pyodide: return "Pyodide";
        case PlatformTagKind::PyEmscripten: return "Emscripten";
        case PlatformTagKind::Ios: return "iOS";
    }
    return std::nullopt;
}

bool PlatformTag::is_arm() const {
    switch (kind) {
        case PlatformTagKind::Manylinux:
        case PlatformTagKind::Manylinux1:
        case PlatformTagKind::Manylinux2010:
        case PlatformTagKind::Manylinux2014:
        case PlatformTagKind::Linux:
        case PlatformTagKind::Musllinux: return arch == Arch::Aarch64;
        case PlatformTagKind::Macos: return binary_format == BinaryFormat::Arm64;
        case PlatformTagKind::Ios:
            return ios_multiarch == IosMultiarch::Arm64Device ||
                   ios_multiarch == IosMultiarch::Arm64Simulator;
        case PlatformTagKind::WinArm64: return true;
        case PlatformTagKind::Android: return android_abi == AndroidAbi::Arm64V8a;
        default: return false;
    }
}

bool PlatformTag::is_x86_64() const {
    switch (kind) {
        case PlatformTagKind::Manylinux:
        case PlatformTagKind::Manylinux1:
        case PlatformTagKind::Manylinux2010:
        case PlatformTagKind::Manylinux2014:
        case PlatformTagKind::Linux:
        case PlatformTagKind::Musllinux: return arch == Arch::X86_64;
        case PlatformTagKind::Macos: return binary_format == BinaryFormat::X86_64;
        case PlatformTagKind::Ios: return ios_multiarch == IosMultiarch::X86_64Simulator;
        case PlatformTagKind::WinAmd64: return true;
        default: return false;
    }
}

bool PlatformTag::is_x86() const {
    switch (kind) {
        case PlatformTagKind::Manylinux:
        case PlatformTagKind::Manylinux1:
        case PlatformTagKind::Manylinux2010:
        case PlatformTagKind::Manylinux2014:
        case PlatformTagKind::Linux:
        case PlatformTagKind::Musllinux: return arch == Arch::X86;
        case PlatformTagKind::Macos: return binary_format == BinaryFormat::I386;
        case PlatformTagKind::Win32: return true;
        default: return false;
    }
}

bool PlatformTag::is_ppc64le() const {
    switch (kind) {
        case PlatformTagKind::Manylinux:
        case PlatformTagKind::Manylinux2014:
        case PlatformTagKind::Linux:
        case PlatformTagKind::Musllinux: return arch == Arch::Powerpc64Le;
        default: return false;
    }
}

bool PlatformTag::is_ppc64() const {
    switch (kind) {
        case PlatformTagKind::Manylinux:
        case PlatformTagKind::Manylinux2014:
        case PlatformTagKind::Linux:
        case PlatformTagKind::Musllinux: return arch == Arch::Powerpc64;
        default: return false;
    }
}

bool PlatformTag::is_s390x() const {
    switch (kind) {
        case PlatformTagKind::Manylinux:
        case PlatformTagKind::Manylinux2014:
        case PlatformTagKind::Linux:
        case PlatformTagKind::Musllinux: return arch == Arch::S390X;
        default: return false;
    }
}

bool PlatformTag::is_riscv64() const {
    switch (kind) {
        case PlatformTagKind::Manylinux:
        case PlatformTagKind::Linux:
        case PlatformTagKind::Musllinux: return arch == Arch::Riscv64;
        default: return false;
    }
}

bool PlatformTag::is_loongarch64() const {
    switch (kind) {
        case PlatformTagKind::Manylinux:
        case PlatformTagKind::Linux:
        case PlatformTagKind::Musllinux: return arch == Arch::LoongArch64;
        default: return false;
    }
}

bool PlatformTag::is_armv7l() const {
    switch (kind) {
        case PlatformTagKind::Manylinux:
        case PlatformTagKind::Manylinux2014:
        case PlatformTagKind::Linux:
        case PlatformTagKind::Musllinux: return arch == Arch::Armv7L;
        default: return false;
    }
}

bool PlatformTag::is_armv6l() const {
    switch (kind) {
        case PlatformTagKind::Manylinux:
        case PlatformTagKind::Manylinux2014:
        case PlatformTagKind::Linux:
        case PlatformTagKind::Musllinux: return arch == Arch::Armv6L;
        default: return false;
    }
}

std::string PlatformTag::to_string() const {
    switch (kind) {
        case PlatformTagKind::Any: return "any";
        case PlatformTagKind::Manylinux:
            return "manylinux_" + std::to_string(major) + "_" + std::to_string(minor) + "_" + std::string(arch_name(arch));
        case PlatformTagKind::Manylinux1:
            return "manylinux1_" + std::string(arch_name(arch));
        case PlatformTagKind::Manylinux2010:
            return "manylinux2010_" + std::string(arch_name(arch));
        case PlatformTagKind::Manylinux2014:
            return "manylinux2014_" + std::string(arch_name(arch));
        case PlatformTagKind::Linux:
            return "linux_" + std::string(arch_name(arch));
        case PlatformTagKind::Musllinux:
            return "musllinux_" + std::to_string(major) + "_" + std::to_string(minor) + "_" + std::string(arch_name(arch));
        case PlatformTagKind::Macos:
            return "macosx_" + std::to_string(major) + "_" + std::to_string(minor) + "_" +
                   std::string(binary_format_name(binary_format));
        case PlatformTagKind::Win32: return "win32";
        case PlatformTagKind::WinAmd64: return "win_amd64";
        case PlatformTagKind::WinArm64: return "win_arm64";
        case PlatformTagKind::WinIa64: return "win_ia64";
        case PlatformTagKind::Android:
            return "android_" + std::to_string(major) + "_" + std::string(android_abi_name(android_abi));
        case PlatformTagKind::FreeBsd:
            return "freebsd_" + release_arch.value;
        case PlatformTagKind::NetBsd:
            return "netbsd_" + release_arch.value;
        case PlatformTagKind::OpenBsd:
            return "openbsd_" + release_arch.value;
        case PlatformTagKind::Dragonfly:
            return "dragonfly_" + release_arch.value;
        case PlatformTagKind::Haiku:
            return "haiku_" + release_arch.value;
        case PlatformTagKind::Illumos:
            return "illumos_" + release_arch.value;
        case PlatformTagKind::Solaris:
            return "solaris_" + release_arch.value + "_64bit";
        case PlatformTagKind::Pyodide:
            return "pyodide_" + std::to_string(major) + "_" + std::to_string(minor) + "_wasm32";
        case PlatformTagKind::PyEmscripten:
            return "pyemscripten_" + std::to_string(major) + "_" + std::to_string(minor) + "_wasm32";
        case PlatformTagKind::Ios:
            return "ios_" + std::to_string(major) + "_" + std::to_string(minor) + "_" +
                   std::string(ios_multiarch_name(ios_multiarch));
    }
    return "";
}

namespace {

// Вспомогательная функция разбора двух чисел major_minor с двумя подчёркиваниями:
// формат `{prefix}{major}_{minor}_{rest}`
bool split_three_underscores(std::string_view rest,
                             std::string_view prefix,
                             std::string_view full,
                             uint16_t& major,
                             uint16_t& minor,
                             std::string_view& tail,
                             std::string& err) {
    auto u1 = rest.find('_');
    if (u1 == std::string_view::npos) {
        err = "Invalid format for " + std::string(prefix) + " platform tag: " + std::string(full);
        return false;
    }
    auto u2 = rest.find('_', u1 + 1);
    if (u2 == std::string_view::npos) {
        err = "Invalid format for " + std::string(prefix) + " platform tag: " + std::string(full);
        return false;
    }
    if (!parse_u16_strict(rest.substr(0, u1), major)) {
        err = "Invalid major version in " + std::string(prefix) + " platform tag: " + std::string(full);
        return false;
    }
    if (!parse_u16_strict(rest.substr(u1 + 1, u2 - u1 - 1), minor)) {
        err = "Invalid minor version in " + std::string(prefix) + " platform tag: " + std::string(full);
        return false;
    }
    tail = rest.substr(u2 + 1);
    if (tail.empty()) {
        err = "Invalid format for " + std::string(prefix) + " platform tag: " + std::string(full);
        return false;
    }
    return true;
}

} // namespace

std::variant<PlatformTag, std::string> PlatformTag::parse(std::string_view s) {
    if (s == "any") return PlatformTag::any();
    if (s == "win32") return PlatformTag::win32();
    if (s == "win_amd64") return PlatformTag::win_amd64();
    if (s == "win_arm64") return PlatformTag::win_arm64();
    if (s == "win_ia64") return PlatformTag::win_ia64();

    auto parse_simple_arch = [&](std::string_view prefix, PlatformTagKind kind) -> std::variant<PlatformTag, std::string> {
        auto rest = s.substr(prefix.size());
        auto a = parse_arch(rest);
        if (auto* arch_val = std::get_if<Arch>(&a)) {
            PlatformTag t;
            t.kind = kind;
            t.arch = *arch_val;
            return t;
        }
        return "Invalid architecture in " + std::string(prefix.substr(0, prefix.size() - 1)) +
               " platform tag: " + std::string(s);
    };

    if (s.substr(0, 10) == "manylinux_") {
        auto rest = s.substr(10);
        uint16_t maj = 0, min = 0;
        std::string_view arch_str;
        std::string err;
        if (!split_three_underscores(rest, "manylinux", s, maj, min, arch_str, err)) {
            return err;
        }
        auto a = parse_arch(arch_str);
        if (auto* arch_val = std::get_if<Arch>(&a)) {
            return PlatformTag::manylinux(maj, min, *arch_val);
        }
        return "Invalid architecture in manylinux platform tag: " + std::string(s);
    }

    if (s.substr(0, 11) == "manylinux1_") return parse_simple_arch("manylinux1_", PlatformTagKind::Manylinux1);
    if (s.substr(0, 14) == "manylinux2010_") return parse_simple_arch("manylinux2010_", PlatformTagKind::Manylinux2010);
    if (s.substr(0, 14) == "manylinux2014_") return parse_simple_arch("manylinux2014_", PlatformTagKind::Manylinux2014);
    if (s.substr(0, 6) == "linux_") return parse_simple_arch("linux_", PlatformTagKind::Linux);

    if (s.substr(0, 10) == "musllinux_") {
        auto rest = s.substr(10);
        uint16_t maj = 0, min = 0;
        std::string_view arch_str;
        std::string err;
        if (!split_three_underscores(rest, "musllinux", s, maj, min, arch_str, err)) {
            return err;
        }
        auto a = parse_arch(arch_str);
        if (auto* arch_val = std::get_if<Arch>(&a)) {
            return PlatformTag::musllinux(maj, min, *arch_val);
        }
        return "Invalid architecture in musllinux platform tag: " + std::string(s);
    }

    if (s.substr(0, 7) == "macosx_") {
        auto rest = s.substr(7);
        uint16_t maj = 0, min = 0;
        std::string_view fmt_str;
        std::string err;
        if (!split_three_underscores(rest, "macosx", s, maj, min, fmt_str, err)) {
            return err;
        }
        auto fmt = parse_binary_format(fmt_str);
        if (auto* fmt_val = std::get_if<BinaryFormat>(&fmt)) {
            return PlatformTag::macos(maj, min, *fmt_val);
        }
        return "Invalid architecture in macosx platform tag: " + std::string(s);
    }

    if (s.substr(0, 8) == "android_") {
        auto rest = s.substr(8);
        auto u = rest.find('_');
        if (u == std::string_view::npos) {
            return "Invalid format for android platform tag: " + std::string(s);
        }
        uint16_t api = 0;
        if (!parse_u16_strict(rest.substr(0, u), api)) {
            return "Invalid API level in android platform tag: " + std::string(s);
        }
        auto abi_str = rest.substr(u + 1);
        if (abi_str.empty()) {
            return "Invalid format for android platform tag: " + std::string(s);
        }
        auto abi = parse_android_abi(abi_str);
        if (auto* abi_val = std::get_if<AndroidAbi>(&abi)) {
            return PlatformTag::android(api, *abi_val);
        }
        return "Invalid architecture in android platform tag: " + std::string(s);
    }

    auto parse_release_os = [&](std::string_view prefix, PlatformTagKind kind) -> std::variant<PlatformTag, std::string> {
        auto rest = s.substr(prefix.size());
        if (rest.empty()) {
            return "Invalid format for " + std::string(prefix.substr(0, prefix.size() - 1)) +
                   " platform tag: " + std::string(s);
        }
        auto ra = ReleaseArch::parse(rest);
        if (auto* ra_val = std::get_if<ReleaseArch>(&ra)) {
            PlatformTag t;
            t.kind = kind;
            t.release_arch = *ra_val;
            return t;
        }
        return "Platform tag must contain only ASCII letters, digits, and underscores: " + std::string(s);
    };

    if (s.substr(0, 8) == "freebsd_") return parse_release_os("freebsd_", PlatformTagKind::FreeBsd);
    if (s.substr(0, 7) == "netbsd_") return parse_release_os("netbsd_", PlatformTagKind::NetBsd);
    if (s.substr(0, 8) == "openbsd_") return parse_release_os("openbsd_", PlatformTagKind::OpenBsd);
    if (s.substr(0, 10) == "dragonfly_") return parse_release_os("dragonfly_", PlatformTagKind::Dragonfly);
    if (s.substr(0, 6) == "haiku_") return parse_release_os("haiku_", PlatformTagKind::Haiku);
    if (s.substr(0, 8) == "illumos_") return parse_release_os("illumos_", PlatformTagKind::Illumos);

    if (s.substr(0, 8) == "solaris_") {
        auto rest = s.substr(8);
        if (rest.empty()) {
            return "Invalid format for solaris platform tag: " + std::string(s);
        }
        if (rest.size() > 6 && rest.substr(rest.size() - 6) == "_64bit") {
            auto ra_str = rest.substr(0, rest.size() - 6);
            auto ra = ReleaseArch::parse(ra_str);
            if (auto* ra_val = std::get_if<ReleaseArch>(&ra)) {
                PlatformTag t;
                t.kind = PlatformTagKind::Solaris;
                t.release_arch = *ra_val;
                return t;
            }
            return "Platform tag must contain only ASCII letters, digits, and underscores: " + std::string(s);
        }
        return "Invalid architecture in solaris platform tag: " + std::string(s);
    }

    auto parse_emscripten_family = [&](std::string_view prefix, PlatformTagKind kind) -> std::variant<PlatformTag, std::string> {
        auto rest = s.substr(prefix.size());
        if (rest.size() < 7 || rest.substr(rest.size() - 7) != "_wasm32") {
            return "Invalid architecture in " + std::string(prefix.substr(0, prefix.size() - 1)) +
                   " platform tag: " + std::string(s);
        }
        auto mid = rest.substr(0, rest.size() - 7);
        auto u = mid.find('_');
        if (u == std::string_view::npos) {
            return "Invalid format for " + std::string(prefix.substr(0, prefix.size() - 1)) +
                   " platform tag: " + std::string(s);
        }
        uint16_t maj = 0, min = 0;
        if (!parse_u16_strict(mid.substr(0, u), maj)) {
            return "Invalid major version in " + std::string(prefix.substr(0, prefix.size() - 1)) +
                   " platform tag: " + std::string(s);
        }
        if (!parse_u16_strict(mid.substr(u + 1), min)) {
            return "Invalid minor version in " + std::string(prefix.substr(0, prefix.size() - 1)) +
                   " platform tag: " + std::string(s);
        }
        PlatformTag t;
        t.kind = kind;
        t.major = maj;
        t.minor = min;
        return t;
    };

    if (s.substr(0, 8) == "pyodide_") return parse_emscripten_family("pyodide_", PlatformTagKind::Pyodide);
    if (s.substr(0, 13) == "pyemscripten_") return parse_emscripten_family("pyemscripten_", PlatformTagKind::PyEmscripten);

    if (s.substr(0, 4) == "ios_") {
        auto rest = s.substr(4);
        uint16_t maj = 0, min = 0;
        std::string_view ma_str;
        std::string err;
        if (!split_three_underscores(rest, "ios", s, maj, min, ma_str, err)) {
            return err;
        }
        auto ma = parse_ios_multiarch(ma_str);
        if (auto* ma_val = std::get_if<IosMultiarch>(&ma)) {
            PlatformTag t;
            t.kind = PlatformTagKind::Ios;
            t.major = maj;
            t.minor = min;
            t.ios_multiarch = *ma_val;
            return t;
        }
        return "Invalid architecture in ios platform tag: " + std::string(s);
    }

    return "Unknown platform tag format: " + std::string(s);
}

PlatformTag PlatformTag::parse_or_throw(std::string_view s) {
    auto res = parse(s);
    if (auto* tag = std::get_if<PlatformTag>(&res)) return *tag;
    throw std::invalid_argument(std::get<std::string>(res));
}

// ============================================================================
// TagPriority
// ============================================================================

std::variant<TagPriority, std::string> TagPriority::from_index(std::size_t index) {
    if (index >= static_cast<std::size_t>(std::numeric_limits<uint32_t>::max())) {
        return "Invalid priority: `" + std::to_string(index) + "`";
    }
    // В апстриме: NonZeroU32::try_from(1 + priority), где priority — обратный индекс.
    // Здесь мы храним приоритет напрямую от 1 до N без переполнения:
    return TagPriority(static_cast<uint32_t>(index + 1));
}

} // namespace yv::tags
