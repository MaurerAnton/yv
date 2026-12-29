#include "yv/configuration/target_triple.hpp"

#include "yv/normalize.hpp"
#include "yv/static.hpp"

#include <algorithm>
#include <cstdlib>

namespace yv::configuration {

namespace {

/// Соответствие смещения внутри блока manylinux (2014, 217, 228, 231..240) реальной минорной версии glibc.
constexpr std::uint16_t kManylinuxMinors[13] = {17, 17, 28, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40};

/// Индекс внутри блока manylinux (начиная с *2014 = 0, *217 = 1, *228 = 2, *231 = 3..*240 = 12).
std::optional<int> manylinux_offset_for_minor(std::uint16_t minor) {
    if (minor == 17) return 1;
    if (minor == 28) return 2;
    if (minor >= 31 && minor <= 40) return 3 + static_cast<int>(minor - 31);
    return std::nullopt;
}

/// Преобразовать `(arch_prefix, minor)` в конкретный вариант manylinux.
std::optional<TargetTripleKind> manylinux_variant_for(std::string_view arch, std::uint16_t minor) {
    if (arch == "loongarch64") {
        if (minor >= 36 && minor <= 40) {
            return static_cast<TargetTripleKind>(
                static_cast<int>(TargetTripleKind::LoongArch64Manylinux236) + (minor - 36));
        }
        return std::nullopt;
    }
    auto offset = manylinux_offset_for_minor(minor);
    if (!offset) return std::nullopt;
    if (arch == "x86_64") {
        return static_cast<TargetTripleKind>(static_cast<int>(TargetTripleKind::X8664Manylinux2014) + *offset);
    }
    if (arch == "aarch64") {
        return static_cast<TargetTripleKind>(static_cast<int>(TargetTripleKind::Aarch64Manylinux2014) + *offset);
    }
    if (arch == "s390x") {
        return static_cast<TargetTripleKind>(static_cast<int>(TargetTripleKind::S390XManylinux2014) + *offset);
    }
    if (arch == "ppc64le" || arch == "powerpc64le") {
        return static_cast<TargetTripleKind>(static_cast<int>(TargetTripleKind::Powerpc64LeManylinux2014) + *offset);
    }
    return std::nullopt;
}

std::optional<std::pair<std::string_view, std::uint16_t>> parse_manylinux_token(
    std::string_view token) {
    // Формат: manylinux2014 (=> 17) или manylinux_2_XX (=> XX).
    if (token == "manylinux2014") return std::make_pair(std::string_view("x86_64"), uint16_t{17});
    if (token.starts_with("manylinux_2_")) {
        auto rest = token.substr(12);
        std::uint16_t minor = 0;
        for (char c : rest) {
            if (c < '0' || c > '9') return std::nullopt;
            minor = static_cast<std::uint16_t>(minor * 10 + (c - '0'));
        }
        return std::make_pair(std::string_view(""), minor);
    }
    return std::nullopt;
}

/// Построить каноническую строку для manylinux-варианта.
std::string manylinux_to_string(TargetTripleKind kind) {
    auto emit = [](std::string_view arch, std::uint16_t minor) {
        return std::string(arch) + "-manylinux_2_" + std::to_string(minor);
    };
    auto probe = [&](std::string_view arch, TargetTripleKind first) -> std::optional<std::string> {
        const int diff = static_cast<int>(kind) - static_cast<int>(first);
        if (diff >= 0 && diff < 13) {
            return emit(arch, kManylinuxMinors[diff]);
        }
        return std::nullopt;
    };
    if (auto s = probe("x86_64", TargetTripleKind::X8664Manylinux2014)) return *s;
    if (auto s = probe("aarch64", TargetTripleKind::Aarch64Manylinux2014)) return *s;
    if (auto s = probe("s390x", TargetTripleKind::S390XManylinux2014)) return *s;
    if (auto s = probe("powerpc64le", TargetTripleKind::Powerpc64LeManylinux2014)) return *s;
    const int la_diff = static_cast<int>(kind) - static_cast<int>(TargetTripleKind::LoongArch64Manylinux236);
    if (la_diff >= 0 && la_diff <= 4) {
        return emit("loongarch64", static_cast<std::uint16_t>(36 + la_diff));
    }
    return "";
}

} // namespace

TargetTriple::TargetTriple(std::string raw) : triple(std::move(raw)) {
    *this = parse(*triple);
}

std::optional<TargetTriple> TargetTriple::try_parse(std::string_view s) noexcept {
    try {
        return parse(s);
    } catch (...) {
        return std::nullopt;
    }
}

TargetTriple TargetTriple::parse(std::string_view s) {
    // Псевдонимы.
    if (s == "windows" || s == "x86_64-pc-windows-msvc" || s == "x8664-pc-windows-msvc") {
        return TargetTriple(TargetTripleKind::X8664PcWindowsMsvc);
    }
    if (s == "aarch64-pc-windows-msvc" || s == "arm64-pc-windows-msvc") {
        return TargetTriple(TargetTripleKind::Aarch64PcWindowsMsvc);
    }
    if (s == "i686-pc-windows-msvc") {
        return TargetTriple(TargetTripleKind::I686PcWindowsMsvc);
    }
    if (s == "linux" || s == "x86_64-unknown-linux-gnu" || s == "x8664-unknown-linux-gnu") {
        return TargetTriple(TargetTripleKind::X8664UnknownLinuxGnu);
    }
    if (s == "macos" || s == "aarch64-apple-darwin") {
        return TargetTriple(TargetTripleKind::Aarch64AppleDarwin);
    }
    if (s == "x86_64-apple-darwin" || s == "x8664-apple-darwin") {
        return TargetTriple(TargetTripleKind::X8664AppleDarwin);
    }
    if (s == "aarch64-unknown-linux-gnu") return TargetTriple(TargetTripleKind::Aarch64UnknownLinuxGnu);
    if (s == "aarch64-unknown-linux-musl") return TargetTriple(TargetTripleKind::Aarch64UnknownLinuxMusl);
    if (s == "x86_64-unknown-linux-musl" || s == "x8664-unknown-linux-musl") {
        return TargetTriple(TargetTripleKind::X8664UnknownLinuxMusl);
    }
    if (s == "s390x-unknown-linux-gnu") return TargetTriple(TargetTripleKind::S390XUnknownLinuxGnu);
    if (s == "powerpc64le-unknown-linux-gnu") return TargetTriple(TargetTripleKind::Powerpc64LeUnknownLinuxGnu);
    if (s == "loongarch64-unknown-linux-gnu") return TargetTriple(TargetTripleKind::LoongArch64UnknownLinuxGnu);
    if (s == "riscv64-unknown-linux" || s == "riscv64-unknown-linux-gnu") {
        return TargetTriple(TargetTripleKind::Riscv64UnknownLinuxGnu);
    }
    if (s == "aarch64-linux-android") return TargetTriple(TargetTripleKind::Aarch64LinuxAndroid);
    if (s == "x86_64-linux-android") return TargetTriple(TargetTripleKind::X8664LinuxAndroid);
    if (s == "wasm32-pyodide_2024_0" || s == "wasm32-pyodide2024" || s == "pyodide_2024_0_wasm32") {
        return TargetTriple(TargetTripleKind::Wasm32Pyodide2024);
    }
    if (s == "wasm32-pyodide_2025_0" || s == "wasm32-pyodide2025" || s == "pyodide_2025_0_wasm32") {
        return TargetTriple(TargetTripleKind::Wasm32Pyodide2025);
    }
    if (s == "wasm32-pyemscripten_2026_0" || s == "wasm32-pyemscripten2026" ||
        s == "pyemscripten_2026_0_wasm32") {
        return TargetTriple(TargetTripleKind::Wasm32PyEmscripten2026_0);
    }
    if (s == "arm64-ios" || s == "aarch64-apple-ios") return TargetTriple(TargetTripleKind::Arm64Ios);
    if (s == "arm64-ios-simulator" || s == "aarch64-apple-ios-simulator") {
        return TargetTriple(TargetTripleKind::Arm64IosSimulator);
    }
    if (s == "x86_64-ios-simulator" || s == "x8664-ios-simulator" || s == "x86_64-apple-ios-simulator") {
        return TargetTriple(TargetTripleKind::X8664IosSimulator);
    }

    // Формат 1: `<arch>-manylinux2014` и `<arch>-manylinux_2_XX`.
    if (const auto dash = s.find("-manylinux"); dash != std::string_view::npos) {
        const auto arch = s.substr(0, dash);
        const auto token = s.substr(dash + 1);
        if (const auto parsed = parse_manylinux_token(token)) {
            if (auto kind = manylinux_variant_for(arch, parsed->second)) {
                return TargetTriple(*kind);
            }
        }
    }

    // Формат 2: `manylinux2014_<arch>` и `manylinux_2_XX_<arch>`.
    if (s.starts_with("manylinux")) {
        // Ищем последний '_', за которым следует архитектура.
        auto parse_arch_digit = [&](std::string_view arch_candidate, std::uint16_t minor) -> std::optional<TargetTripleKind> {
            return manylinux_variant_for(arch_candidate, minor);
        };
        // `manylinux2014_<arch>`
        if (s.starts_with("manylinux2014_")) {
            auto arch = s.substr(14);
            if (auto k = parse_arch_digit(arch, 17)) return TargetTriple(*k);
        }
        // `manylinux_2_<minor>_<arch>`
        if (s.starts_with("manylinux_2_")) {
            std::size_t pos = 12;
            std::uint16_t minor = 0;
            bool has_digit = false;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
                has_digit = true;
                minor = static_cast<std::uint16_t>(minor * 10 + (s[pos] - '0'));
                ++pos;
            }
            if (has_digit && pos < s.size() && s[pos] == '_') {
                auto arch = s.substr(pos + 1);
                if (auto k = parse_arch_digit(arch, minor)) return TargetTriple(*k);
            }
        }
    }

    throw std::invalid_argument("Unknown target triple: `" + std::string(s) + "`");
}

std::string TargetTriple::to_string() const {
    if (!kind.has_value()) {
        return triple.value_or("");
    }
    switch (*kind) {
        case TargetTripleKind::Windows: return "windows";
        case TargetTripleKind::Linux: return "linux";
        case TargetTripleKind::Macos: return "macos";
        case TargetTripleKind::X8664PcWindowsMsvc: return "x86_64-pc-windows-msvc";
        case TargetTripleKind::Aarch64PcWindowsMsvc: return "aarch64-pc-windows-msvc";
        case TargetTripleKind::I686PcWindowsMsvc: return "i686-pc-windows-msvc";
        case TargetTripleKind::X8664UnknownLinuxGnu: return "x86_64-unknown-linux-gnu";
        case TargetTripleKind::Aarch64AppleDarwin: return "aarch64-apple-darwin";
        case TargetTripleKind::X8664AppleDarwin: return "x86_64-apple-darwin";
        case TargetTripleKind::Aarch64UnknownLinuxGnu: return "aarch64-unknown-linux-gnu";
        case TargetTripleKind::Aarch64UnknownLinuxMusl: return "aarch64-unknown-linux-musl";
        case TargetTripleKind::X8664UnknownLinuxMusl: return "x86_64-unknown-linux-musl";
        case TargetTripleKind::S390XUnknownLinuxGnu: return "s390x-unknown-linux-gnu";
        case TargetTripleKind::Powerpc64LeUnknownLinuxGnu: return "powerpc64le-unknown-linux-gnu";
        case TargetTripleKind::LoongArch64UnknownLinuxGnu: return "loongarch64-unknown-linux-gnu";
        case TargetTripleKind::Riscv64UnknownLinuxGnu: return "riscv64-unknown-linux";
        case TargetTripleKind::Aarch64LinuxAndroid: return "aarch64-linux-android";
        case TargetTripleKind::X8664LinuxAndroid: return "x86_64-linux-android";
        case TargetTripleKind::Wasm32Pyodide2024: return "wasm32-pyodide_2024_0";
        case TargetTripleKind::Wasm32Pyodide2025: return "wasm32-pyodide_2025_0";
        case TargetTripleKind::Wasm32PyEmscripten2026_0: return "wasm32-pyemscripten_2026_0";
        case TargetTripleKind::Arm64Ios: return "arm64-ios";
        case TargetTripleKind::Arm64IosSimulator: return "arm64-ios-simulator";
        case TargetTripleKind::X8664IosSimulator: return "x86_64-ios-simulator";
        default: {
            auto ml = manylinux_to_string(*kind);
            if (!ml.empty()) return ml;
            return "";
        }
    }
}

bool TargetTriple::manylinux_compatible() const noexcept {
    if (!kind.has_value()) return false;
    switch (*kind) {
        case TargetTripleKind::Windows:
        case TargetTripleKind::Macos:
        case TargetTripleKind::X8664PcWindowsMsvc:
        case TargetTripleKind::Aarch64PcWindowsMsvc:
        case TargetTripleKind::I686PcWindowsMsvc:
        case TargetTripleKind::Aarch64AppleDarwin:
        case TargetTripleKind::X8664AppleDarwin:
        case TargetTripleKind::Aarch64LinuxAndroid:
        case TargetTripleKind::X8664LinuxAndroid:
        case TargetTripleKind::Wasm32Pyodide2024:
        case TargetTripleKind::Wasm32Pyodide2025:
        case TargetTripleKind::Wasm32PyEmscripten2026_0:
        case TargetTripleKind::Arm64Ios:
        case TargetTripleKind::Arm64IosSimulator:
        case TargetTripleKind::X8664IosSimulator:
            return false;
        default:
            return true;
    }
}

} // namespace yv::configuration
