#include "yv/python_types/download_request.hpp"
#include "yv/python_types/request.hpp"

#include <sstream>
#include <vector>

namespace yv::python {

bool ArchRequest::satisfied_by(const platform::Platform& plat) const {
    if (kind == Kind::Explicit) {
        return plat.arch == arch;
    }
    return plat.arch.family == arch.family;
}

PlatformRequest PlatformRequest::with_default_arch(std::optional<platform::Arch> default_arch) const {
    PlatformRequest copy = *this;
    if (!copy.arch && default_arch) {
        copy.arch = ArchRequest::environment(*default_arch);
    }
    return copy;
}

bool PlatformRequest::matches(const platform::Platform& plat) const {
    if (os && !os->supports(plat.os)) return false;
    if (arch && !arch->satisfied_by(plat)) return false;
    if (libc && *libc != plat.libc) return false;
    return true;
}

std::string PlatformRequest::to_string() const {
    std::ostringstream oss;
    oss << (os ? os->to_string() : "any") << '-'
        << (arch ? arch->to_string() : "any") << '-'
        << (libc ? libc->to_string() : "any");
    return oss.str();
}

PythonDownloadRequest::PythonDownloadRequest(std::optional<VersionRequest> ver,
                                             std::optional<ImplementationName> impl,
                                             std::optional<ArchRequest> ar,
                                             std::optional<platform::Os> o,
                                             std::optional<platform::Libc> l,
                                             std::optional<bool> pre)
    : version(std::move(ver))
    , implementation(impl)
    , arch(std::move(ar))
    , os(o)
    , libc(l)
    , prereleases(pre) {}

std::variant<PythonDownloadRequest, PythonDownloadRequestError> PythonDownloadRequest::parse(
    std::string_view s) {
    if (s.empty()) {
        return PythonDownloadRequestError(DownloadRequestErrorKind::EmptyRequest,
                                          "Empty Python download request");
    }

    // Разбор форматов: <impl>-<ver>-<os>-<arch>-<libc>, <impl>-<ver>, <ver>-<os>-<arch>-<libc>
    std::vector<std::string_view> parts;
    size_t start = 0;
    while (start <= s.size()) {
        auto pos = s.find('-', start);
        if (pos == std::string_view::npos) {
            parts.push_back(s.substr(start));
            break;
        }
        parts.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }

    if (parts.size() > 6) {
        return PythonDownloadRequestError(DownloadRequestErrorKind::TooManyParts,
                                          "Too many hyphen-separated parts in `" + std::string(s) + "`");
    }

    PythonDownloadRequest req;
    size_t idx = 0;

    // 1. Опциональное имя реализации
    if (idx < parts.size()) {
        if (parts[idx] == "any") {
            ++idx;
        } else {
            auto impl = parse_implementation_name(parts[idx]);
            if (std::holds_alternative<ImplementationName>(impl)) {
                req.implementation = std::get<ImplementationName>(impl);
                ++idx;
            }
        }
    }

    // 2. Опциональная версия (с возможным +variant)
    if (idx < parts.size()) {
        if (parts[idx] == "any") {
            req.version = VersionRequest::make_any();
            ++idx;
        } else {
            auto ver = VersionRequest::parse(parts[idx]);
            if (std::holds_alternative<VersionRequest>(ver)) {
                req.version = std::get<VersionRequest>(ver);
                ++idx;
            }
        }
    }

    // 3. ОС
    if (idx < parts.size()) {
        if (parts[idx] != "any") {
            auto parsed_os = platform::Os::parse(parts[idx]);
            if (std::holds_alternative<platform::Error>(parsed_os)) {
                return PythonDownloadRequestError(DownloadRequestErrorKind::InvalidRequestPlatform,
                                                  std::get<platform::Error>(parsed_os).what());
            }
            req.os = std::get<platform::Os>(parsed_os);
        }
        ++idx;
    }

    // 4. Архитектура
    if (idx < parts.size()) {
        if (parts[idx] != "any") {
            auto parsed_arch = platform::Arch::parse(parts[idx]);
            if (std::holds_alternative<platform::Error>(parsed_arch)) {
                return PythonDownloadRequestError(DownloadRequestErrorKind::InvalidRequestPlatform,
                                                  std::get<platform::Error>(parsed_arch).what());
            }
            req.arch = ArchRequest::explicit_arch(std::get<platform::Arch>(parsed_arch));
        }
        ++idx;
    }

    // 5. Libc
    if (idx < parts.size()) {
        if (parts[idx] != "any") {
            auto parsed_libc = platform::Libc::parse(parts[idx]);
            if (std::holds_alternative<platform::Error>(parsed_libc)) {
                return PythonDownloadRequestError(DownloadRequestErrorKind::InvalidRequestPlatform,
                                                  std::get<platform::Error>(parsed_libc).what());
            }
            req.libc = std::get<platform::Libc>(parsed_libc);
        }
        ++idx;
    }

    if (!req.implementation && !req.version && !req.os && !req.arch && !req.libc) {
        return PythonDownloadRequestError(DownloadRequestErrorKind::InvalidPythonVersion,
                                          "Invalid Python download request `" + std::string(s) + "`");
    }

    return req;
}

std::optional<PythonDownloadRequest> PythonDownloadRequest::from_request(const PythonRequest& request) {
    switch (request.kind()) {
        case PythonRequest::Kind::Default:
            return PythonDownloadRequest{};
        case PythonRequest::Kind::Any: {
            PythonDownloadRequest r;
            r.version = VersionRequest::make_any();
            return r;
        }
        case PythonRequest::Kind::Version: {
            PythonDownloadRequest r;
            r.version = request.version_request();
            return r;
        }
        case PythonRequest::Kind::Implementation: {
            PythonDownloadRequest r;
            r.implementation = request.implementation();
            return r;
        }
        case PythonRequest::Kind::ImplementationVersion: {
            const auto& iv = request.implementation_version();
            PythonDownloadRequest r;
            r.implementation = iv.first;
            r.version = iv.second;
            return r;
        }
        case PythonRequest::Kind::Key:
            return request.key();
        default:
            return std::nullopt;
    }
}

std::variant<PythonDownloadRequest, LenientImplementationName>
PythonDownloadRequest::from_installation_key(const PythonInstallationKey& key) {
    auto impl = key.implementation.into_implementation();
    if (std::holds_alternative<ImplementationError>(impl)) {
        return key.implementation;
    }
    PythonDownloadRequest r;
    r.implementation = std::get<ImplementationName>(impl);
    r.version = VersionRequest::from_components(key.major, key.minor, key.patch,
                                                key.prerelease, key.variant);
    r.os = key.platform.os;
    r.arch = ArchRequest::explicit_arch(key.platform.arch);
    r.libc = key.platform.libc;
    r.prereleases = key.prerelease.has_value();
    return r;
}

PythonDownloadRequest PythonDownloadRequest::with_implementation(ImplementationName impl) const {
    auto copy = *this; copy.implementation = impl; return copy;
}
PythonDownloadRequest PythonDownloadRequest::with_version(VersionRequest ver) const {
    auto copy = *this; copy.version = std::move(ver); return copy;
}
PythonDownloadRequest PythonDownloadRequest::with_arch(platform::Arch a) const {
    auto copy = *this; copy.arch = ArchRequest::explicit_arch(a); return copy;
}
PythonDownloadRequest PythonDownloadRequest::with_default_arch(std::optional<platform::Arch> a) const {
    auto copy = *this;
    if (!copy.arch && a) copy.arch = ArchRequest::environment(*a);
    return copy;
}
PythonDownloadRequest PythonDownloadRequest::with_any_arch() const {
    auto copy = *this; copy.arch.reset(); return copy;
}
PythonDownloadRequest PythonDownloadRequest::with_os(platform::Os o) const {
    auto copy = *this; copy.os = o; return copy;
}
PythonDownloadRequest PythonDownloadRequest::with_libc(platform::Libc l) const {
    auto copy = *this; copy.libc = l; return copy;
}
PythonDownloadRequest PythonDownloadRequest::with_prereleases(bool allowed) const {
    auto copy = *this; copy.prereleases = allowed; return copy;
}

std::variant<PythonDownloadRequest, PythonDownloadRequestError> PythonDownloadRequest::fill_platform() const {
    auto copy = *this;
    auto env_plat = platform::Platform::from_env();
    if (std::holds_alternative<platform::Error>(env_plat)) {
        return PythonDownloadRequestError(DownloadRequestErrorKind::LibcDetection,
                                          std::get<platform::Error>(env_plat).what());
    }
    const auto& p = std::get<platform::Platform>(env_plat);
    if (!copy.os) copy.os = p.os;
    if (!copy.arch) copy.arch = ArchRequest::environment(p.arch);
    if (!copy.libc) copy.libc = p.libc;
    return copy;
}

std::variant<PythonDownloadRequest, PythonDownloadRequestError> PythonDownloadRequest::fill_build_from_env() const {
    auto copy = *this;
    auto impl = copy.implementation.value_or(ImplementationName::CPython);
    auto b = python_build_version_from_env(impl);
    if (std::holds_alternative<BuildVersionError>(b)) {
        return PythonDownloadRequestError(DownloadRequestErrorKind::BuildVersion,
                                          std::get<BuildVersionError>(b).what());
    }
    auto val = std::get<std::optional<std::string>>(b);
    if (val && !copy.build) copy.build = *val;
    return copy;
}

std::variant<PythonDownloadRequest, PythonDownloadRequestError> PythonDownloadRequest::fill() const {
    auto copy = *this;
    if (!copy.implementation) copy.implementation = ImplementationName::CPython;
    auto with_plat = copy.fill_platform();
    if (std::holds_alternative<PythonDownloadRequestError>(with_plat)) return with_plat;
    return std::get<PythonDownloadRequest>(with_plat).fill_build_from_env();
}

PythonDownloadRequest PythonDownloadRequest::unset_defaults() const {
    auto copy = *this;
    if (copy.arch && copy.arch->kind == ArchRequest::Kind::Environment) copy.arch.reset();
    return copy;
}

PythonDownloadRequest PythonDownloadRequest::without_patch() const {
    auto copy = *this;
    if (copy.version) copy.version = copy.version->without_patch();
    return copy;
}

std::optional<std::string> PythonDownloadRequest::simplified_display() const {
    auto cleaned = unset_defaults();
    if (!cleaned.implementation && !cleaned.version && !cleaned.os && !cleaned.arch && !cleaned.libc) {
        return std::nullopt;
    }
    return cleaned.to_string();
}

bool PythonDownloadRequest::satisfied_by_key(const PythonInstallationKey& key) const {
    if (implementation) {
        if (!key.implementation.is_known() || key.implementation.known_value() != *implementation) {
            return false;
        }
    }
    if (version && !version->matches_major_minor_patch_prerelease(
                       key.major, key.minor, key.patch, key.prerelease)) {
        return false;
    }
    if (version && version->get_variant() && *version->get_variant() != PythonVariant::Default &&
        *version->get_variant() != key.variant) {
        return false;
    }
    if (!platform_request().matches(key.platform)) return false;
    if (!allows_prereleases() && key.prerelease.has_value()) return false;
    if (!allows_debug() && variant_is_debug(key.variant)) return false;
    return true;
}

bool PythonDownloadRequest::allows_prereleases() const {
    if (prereleases.has_value()) return *prereleases;
    return version && version->allows_prereleases();
}

bool PythonDownloadRequest::allows_debug() const {
    return version && version->is_debug();
}

bool PythonDownloadRequest::allows_alternative_implementations() const {
    return implementation.has_value() && *implementation != ImplementationName::CPython;
}

PlatformRequest PythonDownloadRequest::platform_request() const {
    return PlatformRequest{os, arch, libc};
}

std::string PythonDownloadRequest::to_string() const {
    std::ostringstream oss;
    oss << (implementation ? std::string(implementation_long_name(*implementation)) : "any") << '-'
        << (version ? version->to_string() : "any") << '-'
        << (os ? os->to_string() : "any") << '-'
        << (arch ? arch->to_string() : "any") << '-'
        << (libc ? libc->to_string() : "any");
    return oss.str();
}

} // namespace yv::python
