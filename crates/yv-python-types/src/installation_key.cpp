#include "yv/python_types/installation_key.hpp"

#include <sstream>
#include <vector>

namespace yv::python {

namespace {

std::vector<std::string_view> split_dash(std::string_view s) {
    std::vector<std::string_view> out;
    size_t start = 0;
    while (start <= s.size()) {
        auto pos = s.find('-', start);
        if (pos == std::string_view::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

} // namespace

PythonInstallationKey PythonInstallationKey::from_version(LenientImplementationName impl,
                                                          const PythonVersion& version,
                                                          platform::Platform plat,
                                                          PythonVariant var) {
    return PythonInstallationKey(std::move(impl),
                                 version.major(),
                                 version.minor(),
                                 version.patch().value_or(0),
                                 version.pre(),
                                 std::move(plat),
                                 var);
}

std::variant<PythonInstallationKey, PythonInstallationKeyError> PythonInstallationKey::parse(
    std::string_view key) {
    // Формат: <impl>-<version>[+<variant>]-<os>-<arch>-<libc>
    auto parts = split_dash(key);
    if (parts.size() < 5) {
        return PythonInstallationKeyError(std::string(key),
                                          "expected `<implementation>-<version>-<os>-<arch>-<libc>`");
    }

    auto impl = LenientImplementationName::parse(parts[0]);
    std::string_view ver_part = parts[1];
    PythonVariant variant = PythonVariant::Default;

    if (auto plus = ver_part.find('+'); plus != std::string_view::npos) {
        auto var_str = ver_part.substr(plus + 1);
        ver_part = ver_part.substr(0, plus);
        auto parsed_var = parse_python_variant(var_str);
        if (!parsed_var) {
            return PythonInstallationKeyError(std::string(key),
                                              "unknown Python variant `" + std::string(var_str) + "`");
        }
        variant = *parsed_var;
    }

    auto parsed_ver = PythonVersion::parse(ver_part);
    if (std::holds_alternative<std::string>(parsed_ver)) {
        return PythonInstallationKeyError(std::string(key), std::get<std::string>(parsed_ver));
    }
    const auto& pv = std::get<PythonVersion>(parsed_ver);

    // Собираем оставшиеся сегменты платформы: os-arch-libc (arch может содержать x86_64_v3)
    std::string_view os_part = parts[2];
    std::string_view libc_part = parts.back();
    std::string arch_str;
    for (size_t i = 3; i + 1 < parts.size(); ++i) {
        if (!arch_str.empty()) arch_str.push_back('-');
        arch_str.append(parts[i]);
    }

    auto plat = platform::Platform::from_parts(os_part, arch_str, libc_part);
    if (std::holds_alternative<platform::Error>(plat)) {
        return PythonInstallationKeyError(std::string(key),
                                          std::get<platform::Error>(plat).what());
    }

    return PythonInstallationKey::from_version(std::move(impl), pv,
                                               std::get<platform::Platform>(plat), variant);
}

LenientImplementationName PythonInstallationKey::effective_implementation() const {
    if (platform.os.is_emscripten()) {
        return LenientImplementationName::known(ImplementationName::Pyodide);
    }
    return implementation;
}

std::string PythonInstallationKey::sys_version() const {
    std::ostringstream oss;
    oss << static_cast<unsigned>(major) << '.'
        << static_cast<unsigned>(minor) << '.'
        << static_cast<unsigned>(patch);
    return oss.str();
}

std::string PythonInstallationKey::executable_name_minor() const {
    std::ostringstream oss;
    oss << effective_implementation().executable_install_name()
        << static_cast<unsigned>(major) << '.' << static_cast<unsigned>(minor)
        << variant_executable_suffix(variant);
    return oss.str();
}

std::string PythonInstallationKey::executable_name_major() const {
    std::ostringstream oss;
    oss << effective_implementation().executable_install_name()
        << static_cast<unsigned>(major)
        << variant_executable_suffix(variant);
    return oss.str();
}

std::string PythonInstallationKey::executable_name() const {
    std::ostringstream oss;
    oss << effective_implementation().executable_install_name()
        << variant_executable_suffix(variant);
    return oss.str();
}

std::string PythonInstallationKey::to_string() const {
    std::ostringstream oss;
    oss << implementation.to_string() << '-'
        << static_cast<unsigned>(major) << '.'
        << static_cast<unsigned>(minor) << '.'
        << static_cast<unsigned>(patch);
    if (prerelease) {
        oss << yv::prerelease_kind_str(prerelease->kind) << prerelease->number;
    }
    oss << variant_display_suffix(variant) << '-'
        << platform.to_string();
    return oss.str();
}

void PythonInstallationKey::cache_key(yv::cache_key::CacheKeyHasher& h) const {
    h.write_str(to_string());
}

bool PythonInstallationKey::operator==(const PythonInstallationKey& other) const {
    return implementation == other.implementation &&
           major == other.major && minor == other.minor && patch == other.patch &&
           prerelease == other.prerelease &&
           platform == other.platform && variant == other.variant;
}

std::strong_ordering PythonInstallationKey::operator<=>(const PythonInstallationKey& other) const {
    if (auto c = implementation <=> other.implementation; c != std::strong_ordering::equal) return c;
    if (auto c = major <=> other.major; c != std::strong_ordering::equal) return c;
    if (auto c = minor <=> other.minor; c != std::strong_ordering::equal) return c;
    if (auto c = patch <=> other.patch; c != std::strong_ordering::equal) return c;
    if (prerelease.has_value() != other.prerelease.has_value()) {
        return prerelease.has_value() ? std::strong_ordering::less : std::strong_ordering::greater;
    }
    if (prerelease && other.prerelease) {
        if (auto c = *prerelease <=> *other.prerelease; c != std::strong_ordering::equal) return c;
    }
    if (auto c = platform <=> other.platform; c != std::strong_ordering::equal) return c;
    return static_cast<uint8_t>(variant) <=> static_cast<uint8_t>(other.variant);
}

std::string PythonInstallationMinorVersionKey::to_string() const {
    std::ostringstream oss;
    oss << key.implementation.to_string() << '-'
        << static_cast<unsigned>(key.major) << '.'
        << static_cast<unsigned>(key.minor)
        << variant_display_suffix(key.variant) << '-'
        << key.platform.to_string();
    return oss.str();
}

void PythonInstallationMinorVersionKey::cache_key(yv::cache_key::CacheKeyHasher& h) const {
    h.write_str(to_string());
}

bool PythonInstallationMinorVersionKey::operator==(const PythonInstallationMinorVersionKey& other) const {
    return (*this <=> other) == std::strong_ordering::equal;
}

std::strong_ordering PythonInstallationMinorVersionKey::operator<=>(
    const PythonInstallationMinorVersionKey& other) const {
    if (auto c = key.implementation <=> other.key.implementation; c != std::strong_ordering::equal) return c;
    if (auto c = key.major <=> other.key.major; c != std::strong_ordering::equal) return c;
    if (auto c = key.minor <=> other.key.minor; c != std::strong_ordering::equal) return c;
    if (auto c = key.platform <=> other.key.platform; c != std::strong_ordering::equal) return c;
    return static_cast<uint8_t>(key.variant) <=> static_cast<uint8_t>(other.key.variant);
}

} // namespace yv::python
