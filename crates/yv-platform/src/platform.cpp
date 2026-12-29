// Реализация yv-platform (порт uv-platform 0.14.0)
#include "yv/platform.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#ifdef __unix__
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#include <windows.h>
#endif

namespace yv::platform {

// ============================================================================
// ArchVariant и Arch
// ============================================================================

std::string_view to_string(ArchVariant variant) {
    switch (variant) {
        case ArchVariant::V2: return "v2";
        case ArchVariant::V3: return "v3";
        case ArchVariant::V4: return "v4";
    }
    return "";
}

std::optional<ArchVariant> parse_arch_variant(std::string_view s) {
    if (s == "v2") return ArchVariant::V2;
    if (s == "v3") return ArchVariant::V3;
    if (s == "v4") return ArchVariant::V4;
    return std::nullopt;
}

std::string_view arch_family_name(ArchFamily family) {
    switch (family) {
        case ArchFamily::Aarch64: return "aarch64";
        case ArchFamily::Armv5te: return "armv5te";
        case ArchFamily::Armv6: return "armv6";
        case ArchFamily::Armv7: return "armv7";
        case ArchFamily::Powerpc: return "powerpc";
        case ArchFamily::Powerpc64: return "powerpc64";
        case ArchFamily::Powerpc64le: return "powerpc64le";
        case ArchFamily::S390x: return "s390x";
        case ArchFamily::X86_32: return "x86_32(i686)";
        case ArchFamily::X86_64: return "x86_64";
        case ArchFamily::LoongArch64: return "loongarch64";
        case ArchFamily::Riscv64: return "riscv64";
        case ArchFamily::Wasm32: return "wasm32";
    }
    return "";
}

namespace {

std::string_view arch_display_name(ArchFamily family) {
    switch (family) {
        case ArchFamily::X86_32: return "x86";
        case ArchFamily::Aarch64: return "aarch64";
        case ArchFamily::Armv5te: return "armv5te";
        case ArchFamily::Armv6: return "armv6";
        case ArchFamily::Armv7: return "armv7";
        case ArchFamily::Powerpc: return "powerpc";
        case ArchFamily::Powerpc64: return "powerpc64";
        case ArchFamily::Powerpc64le: return "powerpc64le";
        case ArchFamily::S390x: return "s390x";
        case ArchFamily::X86_64: return "x86_64";
        case ArchFamily::LoongArch64: return "loongarch64";
        case ArchFamily::Riscv64: return "riscv64";
        case ArchFamily::Wasm32: return "wasm32";
    }
    return "";
}

} // namespace

std::variant<ArchFamily, Error> parse_arch_family(std::string_view s) {
    if (s == "x86") return ArchFamily::X86_32;
    if (s == "i686" || s == "i386" || s == "x86_32") return ArchFamily::X86_32;
    if (s == "x86_64" || s == "amd64") return ArchFamily::X86_64;
    if (s == "aarch64" || s == "arm64") return ArchFamily::Aarch64;
    if (s == "armv5te" || s == "armv5tel") return ArchFamily::Armv5te;
    if (s == "armv6" || s == "armv6l") return ArchFamily::Armv6;
    if (s == "armv7" || s == "armv7l") return ArchFamily::Armv7;
    if (s == "powerpc" || s == "ppc") return ArchFamily::Powerpc;
    if (s == "powerpc64" || s == "ppc64") return ArchFamily::Powerpc64;
    if (s == "powerpc64le" || s == "ppc64le") return ArchFamily::Powerpc64le;
    if (s == "s390x") return ArchFamily::S390x;
    if (s == "loongarch64") return ArchFamily::LoongArch64;
    if (s == "riscv64" || s == "riscv64gc") return ArchFamily::Riscv64;
    if (s == "wasm32") return ArchFamily::Wasm32;
    return Error(ErrorKind::UnknownArch, "Unknown architecture: " + std::string(s));
}

Arch Arch::from_env() {
#if defined(__x86_64__) || defined(_M_X64)
    return Arch(ArchFamily::X86_64);
#elif defined(__i386__) || defined(_M_IX86)
    return Arch(ArchFamily::X86_32);
#elif defined(__aarch64__) || defined(_M_ARM64)
    return Arch(ArchFamily::Aarch64);
#elif defined(__arm__) || defined(_M_ARM)
#if defined(__ARM_ARCH) && (__ARM_ARCH >= 7)
    return Arch(ArchFamily::Armv7);
#elif defined(__ARM_ARCH) && (__ARM_ARCH == 6)
    return Arch(ArchFamily::Armv6);
#else
    return Arch(ArchFamily::Armv7);
#endif
#elif defined(__powerpc64__)
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    return Arch(ArchFamily::Powerpc64le);
#else
    return Arch(ArchFamily::Powerpc64);
#endif
#elif defined(__powerpc__)
    return Arch(ArchFamily::Powerpc);
#elif defined(__s390x__)
    return Arch(ArchFamily::S390x);
#elif defined(__riscv) && (__riscv_xlen == 64)
    return Arch(ArchFamily::Riscv64);
#elif defined(__loongarch64)
    return Arch(ArchFamily::LoongArch64);
#elif defined(__wasm32__)
    return Arch(ArchFamily::Wasm32);
#else
    return Arch(ArchFamily::X86_64);
#endif
}

std::variant<Arch, Error> Arch::parse(std::string_view s) {
    // Сначала проверяем наличие варианта через последний '_'
    auto pos = s.rfind('_');
    if (pos != std::string_view::npos) {
        auto fam_sv = s.substr(0, pos);
        auto var_sv = s.substr(pos + 1);
        auto fam_res = parse_arch_family(fam_sv);
        auto var_res = parse_arch_variant(var_sv);
        if (std::holds_alternative<ArchFamily>(fam_res) && var_res.has_value()) {
            ArchFamily fam = std::get<ArchFamily>(fam_res);
            if (fam != ArchFamily::X86_64) {
                return Error(ErrorKind::UnsupportedVariant,
                             "Unsupported variant `" + std::string(var_sv) +
                                 "` for architecture `" +
                                 std::string(arch_family_name(fam)) + "`");
            }
            return Arch(fam, *var_res);
        }
    }
    auto fam_res = parse_arch_family(s);
    if (auto* err = std::get_if<Error>(&fam_res)) {
        return std::variant<Arch, Error>(std::in_place_type<Error>, *err);
    }
    return Arch(std::get<ArchFamily>(fam_res), std::nullopt);
}

Arch Arch::from_tags_arch(yv::tags::Arch arch) {
    switch (arch) {
        case yv::tags::Arch::Aarch64: return Arch(ArchFamily::Aarch64);
        case yv::tags::Arch::Armv5TEL: return Arch(ArchFamily::Armv5te);
        case yv::tags::Arch::Armv6L: return Arch(ArchFamily::Armv6);
        case yv::tags::Arch::Armv7L: return Arch(ArchFamily::Armv7);
        case yv::tags::Arch::S390X: return Arch(ArchFamily::S390x);
        case yv::tags::Arch::Powerpc: return Arch(ArchFamily::Powerpc);
        case yv::tags::Arch::Powerpc64: return Arch(ArchFamily::Powerpc64);
        case yv::tags::Arch::Powerpc64Le: return Arch(ArchFamily::Powerpc64le);
        case yv::tags::Arch::X86: return Arch(ArchFamily::X86_32);
        case yv::tags::Arch::X86_64: return Arch(ArchFamily::X86_64);
        case yv::tags::Arch::LoongArch64: return Arch(ArchFamily::LoongArch64);
        case yv::tags::Arch::Riscv64: return Arch(ArchFamily::Riscv64);
        case yv::tags::Arch::Wasm32: return Arch(ArchFamily::Wasm32);
    }
    return Arch(ArchFamily::X86_64);
}

namespace {

uint8_t arch_preference(ArchFamily self, const Os& os, ArchFamily native) {
    if (self == native) return 0;
    if (!os.is_windows()) return 3;
    // Windows ARM64 эмулирует x86_64 и 32-битный x86; x86_64 эмулирует 32-битный x86.
    if (native == ArchFamily::Aarch64 && self == ArchFamily::X86_64) return 1;
    if ((native == ArchFamily::Aarch64 || native == ArchFamily::X86_64) &&
        self == ArchFamily::X86_32) {
        return 2;
    }
    return 3;
}

} // namespace

std::strong_ordering Arch::cmp_for_os(const Arch& other, const Os& os, const Arch& native) const {
    if (family == other.family) {
        return variant <=> other.variant;
    }
    uint8_t p_self = arch_preference(family, os, native.family);
    uint8_t p_other = arch_preference(other.family, os, native.family);
    if (p_self != p_other) {
        return p_self <=> p_other;
    }
    return arch_family_name(family) <=> arch_family_name(other.family);
}

std::string Arch::to_string() const {
    std::string out(arch_display_name(family));
    if (variant) {
        out.push_back('_');
        out += yv::platform::to_string(*variant);
    }
    return out;
}

std::strong_ordering Arch::operator<=>(const Arch& other) const {
    return cmp_for_os(other, Os::from_env(), Arch::from_env());
}

// ============================================================================
// Os
// ============================================================================

Os Os::from_env() {
#if defined(__ANDROID__)
    return Os(OsKind::Android);
#elif defined(__linux__)
    return Os(OsKind::Linux);
#elif defined(__APPLE__)
#if TARGET_OS_IPHONE
    return Os(OsKind::Ios);
#else
    return Os(OsKind::Macos);
#endif
#elif defined(_WIN32)
    return Os(OsKind::Windows);
#elif defined(__FreeBSD__)
    return Os(OsKind::FreeBsd);
#elif defined(__NetBSD__)
    return Os(OsKind::NetBsd);
#elif defined(__OpenBSD__)
    return Os(OsKind::OpenBsd);
#elif defined(__DragonFly__)
    return Os(OsKind::Dragonfly);
#elif defined(__illumos__)
    return Os(OsKind::Illumos);
#elif defined(__HAIKU__)
    return Os(OsKind::Haiku);
#elif defined(__EMSCRIPTEN__)
    return Os(OsKind::Emscripten);
#else
    return Os(OsKind::Linux);
#endif
}

std::variant<Os, Error> Os::parse(std::string_view s) {
    if (s == "linux") return Os(OsKind::Linux);
    if (s == "macos" || s == "darwin") return Os(OsKind::Macos);
    if (s == "windows" || s == "win32") return Os(OsKind::Windows);
    if (s == "freebsd") return Os(OsKind::FreeBsd);
    if (s == "netbsd") return Os(OsKind::NetBsd);
    if (s == "openbsd") return Os(OsKind::OpenBsd);
    if (s == "dragonfly") return Os(OsKind::Dragonfly);
    if (s == "illumos") return Os(OsKind::Illumos);
    if (s == "haiku") return Os(OsKind::Haiku);
    if (s == "emscripten" || s == "pyodide" || s == "pyemscripten") return Os(OsKind::Emscripten);
    if (s == "ios") return Os(OsKind::Ios);
    if (s == "solaris") return Os(OsKind::Solaris);
    if (s == "android") return Os(OsKind::Android);
    return Error(ErrorKind::UnknownOs, "Unknown operating system: " + std::string(s));
}

Os Os::from_tags_os(const yv::tags::Os& os) {
    switch (os.kind) {
        case yv::tags::Os::Kind::Dragonfly: return Os(OsKind::Dragonfly);
        case yv::tags::Os::Kind::FreeBsd: return Os(OsKind::FreeBsd);
        case yv::tags::Os::Kind::Haiku: return Os(OsKind::Haiku);
        case yv::tags::Os::Kind::Illumos: return Os(OsKind::Illumos);
        case yv::tags::Os::Kind::Macos: return Os(OsKind::Macos);
        case yv::tags::Os::Kind::Manylinux:
        case yv::tags::Os::Kind::Musllinux:
        case yv::tags::Os::Kind::Android: return Os(OsKind::Linux);
        case yv::tags::Os::Kind::NetBsd: return Os(OsKind::NetBsd);
        case yv::tags::Os::Kind::OpenBsd: return Os(OsKind::OpenBsd);
        case yv::tags::Os::Kind::Windows: return Os(OsKind::Windows);
        case yv::tags::Os::Kind::Pyodide:
        case yv::tags::Os::Kind::PyEmscripten: return Os(OsKind::Emscripten);
        case yv::tags::Os::Kind::Ios: return Os(OsKind::Ios);
    }
    return Os(OsKind::Linux);
}

std::string Os::to_string() const {
    switch (kind) {
        case OsKind::Linux: return "linux";
        case OsKind::Macos: return "macos";
        case OsKind::Windows: return "windows";
        case OsKind::FreeBsd: return "freebsd";
        case OsKind::NetBsd: return "netbsd";
        case OsKind::OpenBsd: return "openbsd";
        case OsKind::Dragonfly: return "dragonfly";
        case OsKind::Illumos: return "illumos";
        case OsKind::Haiku: return "haiku";
        case OsKind::Emscripten: return "emscripten";
        case OsKind::Ios: return "ios";
        case OsKind::Solaris: return "solaris";
        case OsKind::Android: return "android";
    }
    return "";
}

// ============================================================================
// Libc
// ============================================================================

std::string_view libc_env_name(LibcEnv env) {
    switch (env) {
        case LibcEnv::Gnu: return "gnu";
        case LibcEnv::Gnueabi: return "gnueabi";
        case LibcEnv::Gnueabihf: return "gnueabihf";
        case LibcEnv::Musl: return "musl";
        case LibcEnv::Musleabi: return "musleabi";
        case LibcEnv::Musleabihf: return "musleabihf";
        case LibcEnv::Msvc: return "msvc";
    }
    return "";
}

std::variant<Libc, Error> Libc::parse(std::string_view s) {
    if (s == "gnu") return Libc(LibcEnv::Gnu);
    if (s == "gnueabi") return Libc(LibcEnv::Gnueabi);
    if (s == "gnueabihf") return Libc(LibcEnv::Gnueabihf);
    if (s == "musl") return Libc(LibcEnv::Musl);
    if (s == "musleabi") return Libc(LibcEnv::Musleabi);
    if (s == "musleabihf") return Libc(LibcEnv::Musleabihf);
    if (s == "msvc") return Libc(LibcEnv::Msvc);
    if (s == "none") return Libc(std::nullopt);
    return Error(ErrorKind::UnknownLibc, "Unknown libc environment: " + std::string(s));
}

Libc Libc::from_tags_os(const yv::tags::Os& os) {
    switch (os.kind) {
        case yv::tags::Os::Kind::Manylinux: return Libc(LibcEnv::Gnu);
        case yv::tags::Os::Kind::Musllinux:
        case yv::tags::Os::Kind::Pyodide:
        case yv::tags::Os::Kind::PyEmscripten: return Libc(LibcEnv::Musl);
        default: return Libc(std::nullopt);
    }
}

std::variant<Libc, Error> Libc::from_env() {
#if defined(__linux__) && !defined(__ANDROID__)
    if (const char* env_val = std::getenv("UV_LIBC"); env_val != nullptr && env_val[0] != '\0') {
        auto parsed = Libc::parse(env_val);
        if (auto* err = std::get_if<Error>(&parsed)) {
            return std::variant<Libc, Error>(std::in_place_type<Error>, *err);
        }
        return std::get<Libc>(parsed);
    }
    auto detected = detect_linux_libc();
    if (auto* err = std::get_if<LibcDetectionError>(&detected)) {
        return Error(ErrorKind::LibcDetectionError, err->what());
    }
    yv::tags::LibcVersion ver = std::get<yv::tags::LibcVersion>(detected);
    // Проверяем, musl это или glibc (по динамическому загрузчику)
    if (auto ld = find_ld_path(); std::holds_alternative<std::filesystem::path>(ld)) {
        const auto& p = std::get<std::filesystem::path>(ld);
        if (p.string().find("musl") != std::string::npos) {
            Arch a = Arch::from_env();
            if (a.family == ArchFamily::Armv7 || a.family == ArchFamily::Armv5te) {
                auto fp = detect_hardware_floating_point_support();
                if (std::holds_alternative<bool>(fp)) {
                    return Libc(std::get<bool>(fp) ? LibcEnv::Musleabihf : LibcEnv::Musleabi);
                }
            }
            (void)ver;
            return Libc(LibcEnv::Musl);
        }
    }
    Arch a = Arch::from_env();
    if (a.family == ArchFamily::Armv7 || a.family == ArchFamily::Armv5te) {
        auto fp = detect_hardware_floating_point_support();
        if (std::holds_alternative<bool>(fp)) {
            return Libc(std::get<bool>(fp) ? LibcEnv::Gnueabihf : LibcEnv::Gnueabi);
        }
    }
    return Libc(LibcEnv::Gnu);
#else
    return Libc(std::nullopt);
#endif
}

std::string Libc::to_string() const {
    if (!env) return "none";
    return std::string(libc_env_name(*env));
}

// ============================================================================
// Platform
// ============================================================================

std::variant<Platform, Error> Platform::from_parts(std::string_view os,
                                                   std::string_view arch,
                                                   std::string_view libc) {
    auto os_res = Os::parse(os);
    if (auto* err = std::get_if<Error>(&os_res)) {
        return std::variant<Platform, Error>(std::in_place_type<Error>, *err);
    }
    auto arch_res = Arch::parse(arch);
    if (auto* err = std::get_if<Error>(&arch_res)) {
        return std::variant<Platform, Error>(std::in_place_type<Error>, *err);
    }
    auto libc_res = Libc::parse(libc);
    if (auto* err = std::get_if<Error>(&libc_res)) {
        return std::variant<Platform, Error>(std::in_place_type<Error>, *err);
    }
    return Platform(std::get<Os>(os_res), std::get<Arch>(arch_res), std::get<Libc>(libc_res));
}

std::variant<Platform, Error> Platform::parse(std::string_view s) {
    std::vector<std::string_view> parts;
    size_t start = 0;
    while (true) {
        auto pos = s.find('-', start);
        if (pos == std::string_view::npos) {
            parts.push_back(s.substr(start));
            break;
        }
        parts.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    if (parts.size() != 3) {
        return Error(ErrorKind::InvalidPlatformFormat,
                     "Invalid platform format: expected exactly 3 parts separated by '-', got " +
                         std::to_string(parts.size()));
    }
    return from_parts(parts[0], parts[1], parts[2]);
}

std::variant<Platform, Error> Platform::parse_target_triple(std::string_view s) {
    std::vector<std::string_view> parts;
    size_t start = 0;
    while (true) {
        auto pos = s.find('-', start);
        if (pos == std::string_view::npos) {
            parts.push_back(s.substr(start));
            break;
        }
        parts.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    if (parts.size() < 3 || parts.size() > 4) {
        return Error(ErrorKind::InvalidPlatformFormat,
                     "Invalid target triple format: expected 3 or 4 parts separated by '-', got " +
                         std::to_string(parts.size()));
    }

    // 1. Архитектура — первая часть
    auto arch_res = Arch::parse(parts[0]);
    if (auto* err = std::get_if<Error>(&arch_res)) {
        return std::variant<Platform, Error>(std::in_place_type<Error>, *err);
    }
    Arch arch = std::get<Arch>(arch_res);

    // 2. ОС — третья часть (или вторая, если 3 части и vendor пропущен)
    std::string_view os_part = parts[2];
    std::string_view abi_part = (parts.size() == 4) ? parts[3] : std::string_view{};

    // Обработка сокращённых 3-частных триплетов вида `x86_64-linux-gnu` или `aarch64-apple-darwin`
    if (parts.size() == 3) {
        // Если вторая часть — известная ОС, то формат `arch-os-abi`
        auto maybe_os = Os::parse(parts[1]);
        if (std::holds_alternative<Os>(maybe_os) && parts[1] != "unknown") {
            os_part = parts[1];
            abi_part = parts[2];
        } else {
            os_part = parts[2];
            abi_part = std::string_view{};
        }
    }

    // Обработка `aarch64-apple-ios-sim` / `aarch64-apple-ios` и `x86_64-apple-ios-simulator`
    if (os_part == "ios" && abi_part == "sim") {
        os_part = "ios";
    }

    auto os_res = Os::parse(os_part);
    if (auto* err = std::get_if<Error>(&os_res)) {
        return std::variant<Platform, Error>(std::in_place_type<Error>, *err);
    }
    Os os = std::get<Os>(os_res);

    // 3. Libc / ABI
    Libc libc;
    if (abi_part.empty()) {
        if (os.is_windows() || os.is_macos()) {
            libc = Libc::none();
        } else if (os.is_linux()) {
            libc = Libc(LibcEnv::Gnu);
        } else {
            libc = Libc::none();
        }
    } else if (abi_part == "msvc" || abi_part == "gnu" || abi_part == "musl" ||
               abi_part == "gnueabi" || abi_part == "gnueabihf" ||
               abi_part == "musleabi" || abi_part == "musleabihf" || abi_part == "none") {
        auto l_res = Libc::parse(abi_part);
        if (auto* err = std::get_if<Error>(&l_res)) {
            return std::variant<Platform, Error>(std::in_place_type<Error>, *err);
        }
        libc = std::get<Libc>(l_res);
        // На Windows/macOS upstream Libc всегда None
        if (os.is_windows() || os.is_macos()) {
            libc = Libc::none();
        }
    } else if (abi_part == "eabi" || abi_part == "eabihf" || abi_part == "sim") {
        libc = Libc::none();
    } else {
        auto l_res = Libc::parse(abi_part);
        if (auto* err = std::get_if<Error>(&l_res)) {
            return std::variant<Platform, Error>(std::in_place_type<Error>, *err);
        }
        libc = std::get<Libc>(l_res);
    }

    return Platform(os, arch, libc);
}

std::variant<Platform, Error> Platform::from_env() {
    Os os = Os::from_env();
    Arch arch = Arch::from_env();
    auto libc_res = Libc::from_env();
    if (auto* err = std::get_if<Error>(&libc_res)) {
        return std::variant<Platform, Error>(std::in_place_type<Error>, *err);
    }
    return Platform(os, arch, std::get<Libc>(libc_res));
}

Platform Platform::from_tags_platform(const yv::tags::Platform& p) {
    return Platform(Os::from_tags_os(p.os()), Arch::from_tags_arch(p.arch()), Libc::from_tags_os(p.os()));
}

bool Platform::supports(const Platform& other) const {
    if (*this == other) return true;
    if (!os.supports(other.os)) return false;
    if (libc != other.libc && !(other.os.is_emscripten() || os.is_emscripten())) {
        return false;
    }
    if (arch == other.arch) return true;
    if (os.is_windows()) {
        if ((arch.family == ArchFamily::X86_64 && other.arch.family == ArchFamily::X86_32) ||
            (arch.family == ArchFamily::Aarch64 && other.arch.family == ArchFamily::X86_64) ||
            (arch.family == ArchFamily::Aarch64 && other.arch.family == ArchFamily::X86_32)) {
            return true;
        }
    }
    if (os.is_macos() && arch.family == ArchFamily::Aarch64 &&
        other.arch.family == ArchFamily::X86_64) {
        return true;
    }
    if (other.arch.is_wasm()) return true;
    if (arch.family != other.arch.family) return false;
    return true;
}

std::string Platform::as_cargo_dist_triple() const {
    std::string arch_name_str;
    if (arch.family == ArchFamily::X86_32) {
        arch_name_str = "i686";
    } else if (arch.family == ArchFamily::Riscv64) {
        arch_name_str = "riscv64gc";
    } else {
        arch_name_str = arch.to_string();
    }

    std::string vendor = "unknown";
    if (os.is_macos()) vendor = "apple";
    else if (os.is_windows()) vendor = "pc";

    std::string os_name = os.is_macos() ? "darwin" : os.to_string();

    std::string abi;
    if (os.is_windows()) {
        abi = "msvc";
    } else if (os.is_linux() && libc.env.has_value()) {
        // Для ARMv7 обобщённый gnu/musl смещается в hard-float eabihf (как в upstream)
        if (arch.family == ArchFamily::Armv7 &&
            (*libc.env == LibcEnv::Gnu || *libc.env == LibcEnv::Musl)) {
            abi = std::string(libc_env_name(*libc.env)) + "eabihf";
        } else {
            abi = std::string(libc_env_name(*libc.env));
        }
    }

    std::string out = arch_name_str + "-" + vendor + "-" + os_name;
    if (!abi.empty()) {
        out += "-" + abi;
    }
    return out;
}

std::string Platform::python_download_triple() const {
    // Соответствует python-build-standalone: armv5tel -> armv5te (в Arch Family уже armv5te)
    std::string arch_name_str;
    if (arch.family == ArchFamily::X86_32) {
        arch_name_str = "i686";
    } else if (arch.family == ArchFamily::Riscv64) {
        arch_name_str = "riscv64gc";
    } else if (arch.family == ArchFamily::Armv5te) {
        arch_name_str = "armv5te";
    } else {
        arch_name_str = arch.to_string();
    }

    std::string vendor = "unknown";
    if (os.is_macos()) vendor = "apple";
    else if (os.is_windows()) vendor = "pc";

    std::string os_name = os.is_macos() ? "darwin" : os.to_string();

    std::string abi;
    if (os.is_windows()) {
        abi = "msvc";
    } else if (os.is_linux() && libc.env.has_value()) {
        if (arch.family == ArchFamily::Armv7 &&
            (*libc.env == LibcEnv::Gnu || *libc.env == LibcEnv::Musl)) {
            abi = std::string(libc_env_name(*libc.env)) + "eabihf";
        } else {
            abi = std::string(libc_env_name(*libc.env));
        }
    }

    std::string out = arch_name_str + "-" + vendor + "-" + os_name;
    if (!abi.empty()) {
        out += "-" + abi;
    }
    return out;
}

std::string Platform::to_string() const {
    return os.to_string() + "-" + arch.to_string() + "-" + libc.to_string();
}

std::strong_ordering Platform::operator<=>(const Platform& other) const {
    if (auto cmp = os.to_string() <=> other.os.to_string(); cmp != 0) return cmp;
    if (auto cmp = arch.cmp_for_os(other.arch, os, Arch::from_env()); cmp != 0) return cmp;
    return libc.to_string() <=> other.libc.to_string();
}

// ============================================================================
// Host system information (host.rs)
// ============================================================================

std::optional<OsType> OsType::from_env() {
#ifdef _WIN32
    return OsType{OsType::Kind::Windows, "Windows"};
#elif defined(__unix__) || defined(__APPLE__)
    struct utsname u{};
    if (uname(&u) == 0) {
        OsType ot;
#if defined(__APPLE__)
        ot.kind = OsType::Kind::Darwin;
#else
        ot.kind = OsType::Kind::Linux;
#endif
        ot.sysname = u.sysname;
        return ot;
    }
    return std::nullopt;
#else
    return std::nullopt;
#endif
}

std::string OsType::to_string() const {
    switch (kind) {
        case Kind::Linux: return sysname.empty() ? "Linux" : sysname;
        case Kind::Darwin: return "Darwin";
        case Kind::Windows: return "Windows";
    }
    return "";
}

std::optional<OsRelease> OsRelease::from_env() {
#ifdef _WIN32
    OsRelease rel;
    rel.kind = OsRelease::Kind::Windows;
    // Используем RtlGetVersion для точной версии без манифеста
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (fn) {
            RTL_OSVERSIONINFOW info{};
            info.dwOSVersionInfoSize = sizeof(info);
            if (fn(&info) == 0) {
                rel.win_major = info.dwMajorVersion;
                rel.win_minor = info.dwMinorVersion;
                rel.win_build = info.dwBuildNumber;
            }
        }
    }
    return rel;
#elif defined(__unix__) || defined(__APPLE__)
    struct utsname u{};
    if (uname(&u) == 0) {
        OsRelease rel;
        rel.kind = OsRelease::Kind::Unix;
        rel.unix_release = u.release;
        return rel;
    }
    return std::nullopt;
#else
    return std::nullopt;
#endif
}

std::string OsRelease::to_string() const {
    if (kind == Kind::Unix) return unix_release;
    return std::to_string(win_major) + "." + std::to_string(win_minor) + "." +
           std::to_string(win_build) + "." + std::to_string(win_revision);
}

LinuxDistributionId LinuxDistributionId::parse(std::string_view id) {
    if (id == "alpine") return LinuxDistributionId{Kind::Alpine, "alpine"};
    if (id == "debian") return LinuxDistributionId{Kind::Debian, "debian"};
    if (id == "ubuntu") return LinuxDistributionId{Kind::Ubuntu, "ubuntu"};
    if (id == "fedora") return LinuxDistributionId{Kind::Fedora, "fedora"};
    if (id == "rocky") return LinuxDistributionId{Kind::Rocky, "rocky"};
    if (id == "almalinux") return LinuxDistributionId{Kind::AlmaLinux, "almalinux"};
    return LinuxDistributionId{Kind::Other, std::string(id)};
}

std::string LinuxDistributionId::to_string() const {
    switch (kind) {
        case Kind::Alpine: return "alpine";
        case Kind::Debian: return "debian";
        case Kind::Ubuntu: return "ubuntu";
        case Kind::Fedora: return "fedora";
        case Kind::Rocky: return "rocky";
        case Kind::AlmaLinux: return "almalinux";
        case Kind::Other: return raw;
    }
    return raw;
}

namespace {

std::string unquote_os_release(std::string_view s) {
    if (s.size() >= 2) {
        if ((s.front() == '"' && s.back() == '"') ||
            (s.front() == '\'' && s.back() == '\'')) {
            return std::string(s.substr(1, s.size() - 2));
        }
    }
    return std::string(s);
}

} // namespace

LinuxOsRelease LinuxOsRelease::parse(std::string_view contents) {
    LinuxOsRelease release;
    std::istringstream iss{std::string(contents)};
    std::string line;
    while (std::getline(iss, line)) {
        // Обрезаем пробелы по краям
        size_t start = 0;
        while (start < line.size() && std::isspace(static_cast<unsigned char>(line[start]))) ++start;
        size_t end = line.size();
        while (end > start && std::isspace(static_cast<unsigned char>(line[end - 1]))) --end;
        std::string_view trimmed(line.data() + start, end - start);
        if (trimmed.empty() || trimmed[0] == '#') continue;
        auto eq = trimmed.find('=');
        if (eq == std::string_view::npos) continue;
        auto key = trimmed.substr(0, eq);
        auto val = unquote_os_release(trimmed.substr(eq + 1));
        if (key == "ID") release.id = LinuxDistributionId::parse(val);
        else if (key == "NAME") release.name = val;
        else if (key == "VERSION_ID") release.version_id = val;
        else if (key == "VERSION_CODENAME") release.version_codename = val;
    }
    return release;
}

std::optional<LinuxOsRelease> LinuxOsRelease::from_env() {
#ifdef __linux__
    auto try_read = [](const char* path) -> std::optional<std::string> {
        std::ifstream ifs(path);
        if (!ifs) return std::nullopt;
        std::ostringstream oss;
        oss << ifs.rdbuf();
        return oss.str();
    };
    if (auto content = try_read("/etc/os-release")) {
        return LinuxOsRelease::parse(*content);
    }
    if (auto content = try_read("/usr/lib/os-release")) {
        return LinuxOsRelease::parse(*content);
    }
    return std::nullopt;
#else
    return std::nullopt;
#endif
}

// ============================================================================
// CPU & libc detection (libc.rs / cpuinfo.rs)
// ============================================================================

bool has_hardware_float_features(std::string_view features) {
    std::istringstream iss{std::string(features)};
    std::string token;
    while (iss >> token) {
        if (token == "vfp" || token == "fp") return true;
    }
    return false;
}

std::variant<bool, Error> detect_hardware_floating_point_support() {
#if defined(__linux__) && defined(__arm__)
    std::ifstream ifs("/proc/cpuinfo");
    if (!ifs) {
        return Error(ErrorKind::UnknownOs, "Failed to read /proc/cpuinfo");
    }
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.rfind("Features", 0) == 0) {
            auto colon = line.find(':');
            if (colon != std::string::npos) {
                return has_hardware_float_features(std::string_view(line).substr(colon + 1));
            }
        }
    }
    return false;
#else
    return false;
#endif
}

std::optional<std::vector<std::string>> dynamic_linker_candidates(const Arch& arch) {
    switch (arch.family) {
        case ArchFamily::X86_64:
            return std::vector<std::string>{"/lib64/ld-linux-x86-64.so.2", "/lib/ld-musl-x86_64.so.1"};
        case ArchFamily::X86_32:
            return std::vector<std::string>{"/lib/ld-linux.so.2", "/lib/ld-musl-i386.so.1"};
        case ArchFamily::Aarch64:
            return std::vector<std::string>{"/lib/ld-linux-aarch64.so.1", "/lib/ld-musl-aarch64.so.1"};
        case ArchFamily::Armv5te:
        case ArchFamily::Armv6:
        case ArchFamily::Armv7:
            return std::vector<std::string>{
                "/lib/ld-linux-armhf.so.3",
                "/lib/ld-linux.so.3",
                "/lib/ld-musl-armhf.so.1",
                "/lib/ld-musl-arm.so.1"};
        case ArchFamily::Powerpc64:
            return std::vector<std::string>{"/lib64/ld64.so.1", "/lib/ld-musl-powerpc64.so.1"};
        case ArchFamily::Powerpc64le:
            return std::vector<std::string>{"/lib64/ld64.so.2", "/lib/ld-musl-powerpc64le.so.1"};
        case ArchFamily::S390x:
            return std::vector<std::string>{"/lib/ld64.so.1", "/lib/ld-musl-s390x.so.1"};
        case ArchFamily::Riscv64:
            return std::vector<std::string>{
                "/lib/ld-linux-riscv64-lp64d.so.1",
                "/lib/ld-linux-riscv64-lp64.so.1",
                "/lib/ld-musl-riscv64.so.1",
                "/lib/ld-musl-riscv64-sp.so.1",
                "/lib/ld-musl-riscv64-sf.so.1"};
        case ArchFamily::LoongArch64:
            return std::vector<std::string>{
                "/lib64/ld-linux-loongarch-lp64d.so.1",
                "/lib64/ld-linux-loongarch-lp64s.so.1",
                "/lib/ld-musl-loongarch64.so.1",
                "/lib/ld-musl-loongarch64-sp.so.1",
                "/lib/ld-musl-loongarch64-sf.so.1"};
        default:
            return std::nullopt;
    }
}

std::optional<std::filesystem::path> find_ld_path_at(const std::filesystem::path& path) {
    yv::tags::SharedLibrary lib(path);
    if (!lib.is_elf() || !lib.interpreter()) return std::nullopt;
    return std::filesystem::path(*lib.interpreter());
}

std::optional<std::filesystem::path> find_ld_path_from_root_and_arch(const std::filesystem::path& root,
                                                                     const Arch& arch) {
    auto candidates = dynamic_linker_candidates(arch);
    if (!candidates) return std::nullopt;
    for (const auto& cand : *candidates) {
        // Убираем ведущий '/', чтобы присоединить к root
        std::string_view rel = cand;
        while (!rel.empty() && rel.front() == '/') rel.remove_prefix(1);
        auto full = root / std::filesystem::path(rel);
        std::error_code ec;
        if (std::filesystem::exists(full, ec)) {
            return full;
        }
    }
    return std::nullopt;
}

std::variant<std::filesystem::path, LibcDetectionError> find_ld_path() {
    static constexpr std::array<const char*, 4> kAttempts = {
        "/bin/sh", "/usr/bin/env", "/bin/dash", "/bin/ls"};
    bool found_any = false;
    for (const char* p : kAttempts) {
        std::error_code ec;
        if (std::filesystem::exists(p, ec)) {
            found_any = true;
            if (auto ld = find_ld_path_at(p)) {
                return *ld;
            }
        }
    }
    if (auto ld = find_ld_path_from_root_and_arch("/", Arch::from_env())) {
        return *ld;
    }
    std::string attempts_str = "/bin/sh, /usr/bin/env, /bin/dash, /bin/ls";
    if (!found_any) {
        return LibcDetectionError(
            LibcDetectionError::Kind::NoCommonBinariesFound,
            "Failed to find any common binaries to determine libc from: " + attempts_str);
    }
    return LibcDetectionError(
        LibcDetectionError::Kind::CoreBinaryParsing,
        "Could not read ELF interpreter from any of the following paths: " + attempts_str);
}

std::optional<yv::tags::LibcVersion> glibc_ld_output_to_version(std::string_view output) {
    return yv::tags::parse_glibc_ld_output(output);
}

std::optional<yv::tags::LibcVersion> musl_ld_output_to_version(std::string_view output) {
    return yv::tags::parse_musl_ld_output(output);
}

std::optional<yv::tags::LibcVersion> parse_ld_symlink_version(const std::filesystem::path& ld_path) {
    std::error_code ec;
    auto target = std::filesystem::read_symlink(ld_path, ec);
    if (ec) return std::nullopt;
    auto fname = target.filename().string();
    // ^ld-([0-9]{1,3})\.([0-9]{1,3})\.so$
    if (fname.rfind("ld-", 0) != 0) return std::nullopt;
    if (fname.size() < 6 || fname.substr(fname.size() - 3) != ".so") return std::nullopt;
    auto mid = std::string_view(fname).substr(3, fname.size() - 6);
    auto dot = mid.find('.');
    if (dot == std::string_view::npos) return std::nullopt;
    auto maj_s = mid.substr(0, dot);
    auto min_s = mid.substr(dot + 1);
    if (maj_s.empty() || maj_s.size() > 3 || min_s.empty() || min_s.size() > 3) return std::nullopt;
    for (char c : maj_s) if (c < '0' || c > '9') return std::nullopt;
    for (char c : min_s) if (c < '0' || c > '9') return std::nullopt;
    uint16_t maj = static_cast<uint16_t>(std::stoi(std::string(maj_s)));
    uint16_t min = static_cast<uint16_t>(std::stoi(std::string(min_s)));
    return yv::tags::LibcVersion{maj, min};
}

namespace {

std::optional<std::string> run_ld_for_output(const std::filesystem::path& ld_path, bool glibc_mode) {
#ifdef __unix__
    int pipefd[2];
    if (pipe(pipefd) != 0) return std::nullopt;
    pid_t pid = fork();
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        if (glibc_mode) {
            char* const argv[] = {const_cast<char*>(ld_path.c_str()), const_cast<char*>("--version"), nullptr};
            execv(ld_path.c_str(), argv);
        } else {
            char* const argv[] = {const_cast<char*>(ld_path.c_str()), nullptr};
            execv(ld_path.c_str(), argv);
        }
        _exit(127);
    } else if (pid > 0) {
        close(pipefd[1]);
        std::string out;
        char buf[512];
        ssize_t n = 0;
        while ((n = read(pipefd[0], buf, sizeof(buf))) > 0) {
            out.append(buf, static_cast<size_t>(n));
        }
        close(pipefd[0]);
        int status = 0;
        waitpid(pid, &status, 0);
        return out;
    }
    close(pipefd[0]);
    close(pipefd[1]);
#endif
    (void)ld_path;
    (void)glibc_mode;
    return std::nullopt;
}

} // namespace

std::variant<yv::tags::LibcVersion, LibcDetectionError> detect_linux_libc() {
    auto ld_res = find_ld_path();
    if (auto* err = std::get_if<LibcDetectionError>(&ld_res)) {
        return std::variant<yv::tags::LibcVersion, LibcDetectionError>(
            std::in_place_type<LibcDetectionError>, *err);
    }
    const auto& ld_path = std::get<std::filesystem::path>(ld_res);

    // 1. Попытка определить musl
    if (auto out = run_ld_for_output(ld_path, false)) {
        if (auto ver = musl_ld_output_to_version(*out)) {
            return *ver;
        }
    }
    // 2. Попытка определить версию glibc из симлинка ld-2.XX.so
    if (auto ver = parse_ld_symlink_version(ld_path)) {
        return *ver;
    }
    // 3. Попытка определить версию glibc через ld.so --version
    if (auto out = run_ld_for_output(ld_path, true)) {
        if (auto ver = glibc_ld_output_to_version(*out)) {
            return *ver;
        }
    }
    return LibcDetectionError(
        LibcDetectionError::Kind::NoLibcFound,
        "Could not detect either glibc version nor musl libc version, at least one of which is required");
}

} // namespace yv::platform
