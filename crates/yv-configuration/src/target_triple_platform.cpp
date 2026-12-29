#include "yv/configuration/target_triple.hpp"

#include <cstdlib>
#include <utility>

namespace yv::configuration {

namespace {

std::optional<std::pair<std::uint16_t, std::uint16_t>> read_env_major_minor(
    const char* env_name) {
    const char* raw = std::getenv(env_name);
    if (!raw || !*raw) return std::nullopt;
    std::string_view sv(raw);
    const auto dot = sv.find('.');
    auto parse_u16 = [](std::string_view part) -> std::optional<std::uint16_t> {
        if (part.empty()) return std::nullopt;
        std::uint32_t val = 0;
        for (char c : part) {
            if (c < '0' || c > '9') return std::nullopt;
            val = val * 10 + static_cast<std::uint32_t>(c - '0');
            if (val > 65535) return std::nullopt;
        }
        return static_cast<std::uint16_t>(val);
    };
    if (dot == std::string_view::npos) {
        auto major = parse_u16(sv);
        if (!major) return std::nullopt;
        return std::make_pair(*major, static_cast<std::uint16_t>(0));
    }
    auto major = parse_u16(sv.substr(0, dot));
    auto minor = parse_u16(sv.substr(dot + 1));
    if (!major || !minor) return std::nullopt;
    return std::make_pair(*major, *minor);
}

std::optional<std::uint16_t> read_android_api_level() {
    const char* raw = std::getenv("ANDROID_API_LEVEL");
    if (!raw || !*raw) return std::nullopt;
    std::uint32_t val = 0;
    for (const char* p = raw; *p; ++p) {
        if (*p < '0' || *p > '9') return std::nullopt;
        val = val * 10 + static_cast<std::uint32_t>(*p - '0');
        if (val > 65535) return std::nullopt;
    }
    return static_cast<std::uint16_t>(val);
}

} // namespace

yv::tags::Platform TargetTriple::platform() const {
    using yv::tags::Arch;
    using yv::tags::Os;
    using yv::tags::Platform;
    if (!kind.has_value()) {
        return Platform::current();
    }
    const auto macos_target = []() {
        return read_env_major_minor("MACOSX_DEPLOYMENT_TARGET").value_or(
            std::make_pair(std::uint16_t{13}, std::uint16_t{0}));
    };
    const auto ios_target = []() {
        return read_env_major_minor("IPHONEOS_DEPLOYMENT_TARGET").value_or(
            std::make_pair(std::uint16_t{13}, std::uint16_t{0}));
    };
    const auto android_target = []() {
        return read_android_api_level().value_or(std::uint16_t{24});
    };

    switch (*kind) {
        case TargetTripleKind::Windows:
        case TargetTripleKind::X8664PcWindowsMsvc:
            return Platform(Os::windows(), Arch::X86_64);
        case TargetTripleKind::Aarch64PcWindowsMsvc:
            return Platform(Os::windows(), Arch::Aarch64);
        case TargetTripleKind::I686PcWindowsMsvc:
            return Platform(Os::windows(), Arch::X86);
        case TargetTripleKind::Linux:
        case TargetTripleKind::X8664UnknownLinuxGnu:
            return Platform(Os::manylinux(2, 28), Arch::X86_64);
        case TargetTripleKind::Aarch64UnknownLinuxGnu:
            return Platform(Os::manylinux(2, 28), Arch::Aarch64);
        case TargetTripleKind::S390XUnknownLinuxGnu:
            return Platform(Os::manylinux(2, 28), Arch::S390X);
        case TargetTripleKind::Powerpc64LeUnknownLinuxGnu:
            return Platform(Os::manylinux(2, 28), Arch::Powerpc64Le);
        case TargetTripleKind::LoongArch64UnknownLinuxGnu:
            return Platform(Os::manylinux(2, 36), Arch::LoongArch64);
        case TargetTripleKind::Riscv64UnknownLinuxGnu:
            return Platform(Os::manylinux(2, 39), Arch::Riscv64);
        case TargetTripleKind::Aarch64UnknownLinuxMusl:
            return Platform(Os::musllinux(1, 2), Arch::Aarch64);
        case TargetTripleKind::X8664UnknownLinuxMusl:
            return Platform(Os::musllinux(1, 2), Arch::X86_64);
        case TargetTripleKind::Macos:
        case TargetTripleKind::Aarch64AppleDarwin: {
            const auto [maj, min] = macos_target();
            return Platform(Os::macos(maj, min), Arch::Aarch64);
        }
        case TargetTripleKind::X8664AppleDarwin: {
            const auto [maj, min] = macos_target();
            return Platform(Os::macos(maj, min), Arch::X86_64);
        }
        case TargetTripleKind::Aarch64LinuxAndroid:
            return Platform(Os::android(android_target()), Arch::Aarch64);
        case TargetTripleKind::X8664LinuxAndroid:
            return Platform(Os::android(android_target()), Arch::X86_64);
        case TargetTripleKind::Wasm32Pyodide2024:
            return Platform(Os::pyodide(2024, 0), Arch::Wasm32);
        case TargetTripleKind::Wasm32Pyodide2025:
            return Platform(Os::pyodide(2025, 0), Arch::Wasm32);
        case TargetTripleKind::Wasm32PyEmscripten2026_0:
            return Platform(Os::py_emscripten(2026, 0), Arch::Wasm32);
        case TargetTripleKind::Arm64Ios: {
            const auto [maj, min] = ios_target();
            return Platform(Os::ios(maj, min, false), Arch::Aarch64);
        }
        case TargetTripleKind::Arm64IosSimulator: {
            const auto [maj, min] = ios_target();
            return Platform(Os::ios(maj, min, true), Arch::Aarch64);
        }
        case TargetTripleKind::X8664IosSimulator: {
            const auto [maj, min] = ios_target();
            return Platform(Os::ios(maj, min, true), Arch::X86_64);
        }
        default:
            break;
    }

    // Manylinux-варианты (таблица смещений для 2014, 217, 228, 231..240).
    static constexpr std::uint16_t kManylinuxMinors[13] = {
        17, 17, 28, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40
    };
    auto ml_platform = [](Arch arch, std::uint16_t minor) {
        return Platform(Os::manylinux(2, minor), arch);
    };
    const int k = static_cast<int>(*kind);
    auto in_range = [&](TargetTripleKind first, TargetTripleKind last) {
        return k >= static_cast<int>(first) && k <= static_cast<int>(last);
    };
    if (in_range(TargetTripleKind::X8664Manylinux2014, TargetTripleKind::X8664Manylinux240)) {
        return ml_platform(Arch::X86_64, kManylinuxMinors[k - static_cast<int>(TargetTripleKind::X8664Manylinux2014)]);
    }
    if (in_range(TargetTripleKind::Aarch64Manylinux2014, TargetTripleKind::Aarch64Manylinux240)) {
        return ml_platform(Arch::Aarch64, kManylinuxMinors[k - static_cast<int>(TargetTripleKind::Aarch64Manylinux2014)]);
    }
    if (in_range(TargetTripleKind::S390XManylinux2014, TargetTripleKind::S390XManylinux240)) {
        return ml_platform(Arch::S390X, kManylinuxMinors[k - static_cast<int>(TargetTripleKind::S390XManylinux2014)]);
    }
    if (in_range(TargetTripleKind::Powerpc64LeManylinux2014, TargetTripleKind::Powerpc64LeManylinux240)) {
        return ml_platform(Arch::Powerpc64Le, kManylinuxMinors[k - static_cast<int>(TargetTripleKind::Powerpc64LeManylinux2014)]);
    }
    if (in_range(TargetTripleKind::LoongArch64Manylinux236, TargetTripleKind::LoongArch64Manylinux240)) {
        return ml_platform(Arch::LoongArch64, static_cast<std::uint16_t>(36 + (k - static_cast<int>(TargetTripleKind::LoongArch64Manylinux236))));
    }
    return Platform::current();
}

yv::MarkerEnvironment TargetTriple::markers(const yv::MarkerEnvironment& base) const {
    yv::MarkerEnvironment env = base;
    if (!kind.has_value()) return env;

    // Определяем соответствующие маркеры платформы паритетно с upstream.
    const auto k = *kind;
    std::string machine;
    std::string system;
    std::string os_name_val = "posix";
    std::string sys_platform = "linux";
    std::string release;
    std::string version;

    auto is_windows = k == TargetTripleKind::Windows ||
                      k == TargetTripleKind::X8664PcWindowsMsvc ||
                      k == TargetTripleKind::Aarch64PcWindowsMsvc ||
                      k == TargetTripleKind::I686PcWindowsMsvc;
    auto is_macos = k == TargetTripleKind::Macos ||
                    k == TargetTripleKind::Aarch64AppleDarwin ||
                    k == TargetTripleKind::X8664AppleDarwin;
    auto is_android = k == TargetTripleKind::Aarch64LinuxAndroid ||
                      k == TargetTripleKind::X8664LinuxAndroid;
    auto is_emscripten = k == TargetTripleKind::Wasm32Pyodide2024 ||
                         k == TargetTripleKind::Wasm32Pyodide2025 ||
                         k == TargetTripleKind::Wasm32PyEmscripten2026_0;
    auto is_ios = k == TargetTripleKind::Arm64Ios ||
                  k == TargetTripleKind::Arm64IosSimulator ||
                  k == TargetTripleKind::X8664IosSimulator;

    if (is_windows) {
        os_name_val = "nt";
        sys_platform = "win32";
        system = "Windows";
        if (k == TargetTripleKind::Aarch64PcWindowsMsvc) machine = "ARM64";
        else if (k == TargetTripleKind::I686PcWindowsMsvc) machine = "x86";
        else machine = "AMD64";
    } else if (is_macos) {
        sys_platform = "darwin";
        system = "Darwin";
        machine = (k == TargetTripleKind::X8664AppleDarwin) ? "x86_64" : "arm64";
    } else if (is_android) {
        sys_platform = "android";
        system = "Android";
        machine = (k == TargetTripleKind::Aarch64LinuxAndroid) ? "aarch64" : "x86_64";
    } else if (is_emscripten) {
        sys_platform = "emscripten";
        system = "Emscripten";
        machine = "wasm32";
        version = "#1";
        if (k == TargetTripleKind::Wasm32Pyodide2024) release = "3.1.58";
        else if (k == TargetTripleKind::Wasm32Pyodide2025) release = "4.0.9";
        else release = "5.0.3";
    } else if (is_ios) {
        sys_platform = "ios";
        system = "iOS";
        machine = (k == TargetTripleKind::X8664IosSimulator) ? "x86_64" : "arm64";
    } else {
        // Linux / manylinux / musllinux.
        system = "Linux";
        sys_platform = "linux";
        os_name_val = "posix";
        machine = platform().arch() == yv::tags::Arch::Aarch64 ? "aarch64"
                : platform().arch() == yv::tags::Arch::S390X ? "s390x"
                : platform().arch() == yv::tags::Arch::Powerpc64Le ? "ppc64le"
                : platform().arch() == yv::tags::Arch::LoongArch64 ? "loongarch64"
                : platform().arch() == yv::tags::Arch::Riscv64 ? "riscv64"
                : "x86_64";
    }

    env.os_name = os_name_val;
    env.platform_machine = machine;
    env.platform_system = system;
    env.sys_platform = sys_platform;
    env.platform_release = release;
    env.platform_version = version;
    return env;
}

} // namespace yv::configuration
