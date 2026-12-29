#include "yv/torch.hpp"

namespace yv::torch {

// ============================================================
// TorchMode
// ============================================================

std::string_view torch_mode_to_string(TorchMode mode) noexcept {
    switch (mode) {
        case TorchMode::Auto: return "auto";
        case TorchMode::Cpu: return "cpu";
        case TorchMode::Cu132: return "cu132";
        case TorchMode::Cu130: return "cu130";
        case TorchMode::Cu129: return "cu129";
        case TorchMode::Cu128: return "cu128";
        case TorchMode::Cu126: return "cu126";
        case TorchMode::Cu125: return "cu125";
        case TorchMode::Cu124: return "cu124";
        case TorchMode::Cu123: return "cu123";
        case TorchMode::Cu122: return "cu122";
        case TorchMode::Cu121: return "cu121";
        case TorchMode::Cu120: return "cu120";
        case TorchMode::Cu118: return "cu118";
        case TorchMode::Cu117: return "cu117";
        case TorchMode::Cu116: return "cu116";
        case TorchMode::Cu115: return "cu115";
        case TorchMode::Cu114: return "cu114";
        case TorchMode::Cu113: return "cu113";
        case TorchMode::Cu112: return "cu112";
        case TorchMode::Cu111: return "cu111";
        case TorchMode::Cu110: return "cu110";
        case TorchMode::Cu102: return "cu102";
        case TorchMode::Cu101: return "cu101";
        case TorchMode::Cu100: return "cu100";
        case TorchMode::Cu92: return "cu92";
        case TorchMode::Cu91: return "cu91";
        case TorchMode::Cu90: return "cu90";
        case TorchMode::Cu80: return "cu80";
        case TorchMode::Rocm72: return "rocm7.2";
        case TorchMode::Rocm71: return "rocm7.1";
        case TorchMode::Rocm70: return "rocm7.0";
        case TorchMode::Rocm64: return "rocm6.4";
        case TorchMode::Rocm63: return "rocm6.3";
        case TorchMode::Rocm624: return "rocm6.2.4";
        case TorchMode::Rocm62: return "rocm6.2";
        case TorchMode::Rocm61: return "rocm6.1";
        case TorchMode::Rocm60: return "rocm6.0";
        case TorchMode::Rocm57: return "rocm5.7";
        case TorchMode::Rocm56: return "rocm5.6";
        case TorchMode::Rocm55: return "rocm5.5";
        case TorchMode::Rocm542: return "rocm5.4.2";
        case TorchMode::Rocm54: return "rocm5.4";
        case TorchMode::Rocm53: return "rocm5.3";
        case TorchMode::Rocm52: return "rocm5.2";
        case TorchMode::Rocm511: return "rocm5.1.1";
        case TorchMode::Rocm42: return "rocm4.2";
        case TorchMode::Rocm41: return "rocm4.1";
        case TorchMode::Rocm401: return "rocm4.0.1";
        case TorchMode::Xpu: return "xpu";
    }
    return "auto";
}

std::optional<TorchMode> parse_torch_mode(std::string_view s) noexcept {
    if (s == "auto") return TorchMode::Auto;
    if (s == "cpu") return TorchMode::Cpu;
    if (s == "cu132") return TorchMode::Cu132;
    if (s == "cu130") return TorchMode::Cu130;
    if (s == "cu129") return TorchMode::Cu129;
    if (s == "cu128") return TorchMode::Cu128;
    if (s == "cu126") return TorchMode::Cu126;
    if (s == "cu125") return TorchMode::Cu125;
    if (s == "cu124") return TorchMode::Cu124;
    if (s == "cu123") return TorchMode::Cu123;
    if (s == "cu122") return TorchMode::Cu122;
    if (s == "cu121") return TorchMode::Cu121;
    if (s == "cu120") return TorchMode::Cu120;
    if (s == "cu118") return TorchMode::Cu118;
    if (s == "cu117") return TorchMode::Cu117;
    if (s == "cu116") return TorchMode::Cu116;
    if (s == "cu115") return TorchMode::Cu115;
    if (s == "cu114") return TorchMode::Cu114;
    if (s == "cu113") return TorchMode::Cu113;
    if (s == "cu112") return TorchMode::Cu112;
    if (s == "cu111") return TorchMode::Cu111;
    if (s == "cu110") return TorchMode::Cu110;
    if (s == "cu102") return TorchMode::Cu102;
    if (s == "cu101") return TorchMode::Cu101;
    if (s == "cu100") return TorchMode::Cu100;
    if (s == "cu92") return TorchMode::Cu92;
    if (s == "cu91") return TorchMode::Cu91;
    if (s == "cu90") return TorchMode::Cu90;
    if (s == "cu80") return TorchMode::Cu80;
    if (s == "rocm7.2") return TorchMode::Rocm72;
    if (s == "rocm7.1") return TorchMode::Rocm71;
    if (s == "rocm7.0") return TorchMode::Rocm70;
    if (s == "rocm6.4") return TorchMode::Rocm64;
    if (s == "rocm6.3") return TorchMode::Rocm63;
    if (s == "rocm6.2.4") return TorchMode::Rocm624;
    if (s == "rocm6.2") return TorchMode::Rocm62;
    if (s == "rocm6.1") return TorchMode::Rocm61;
    if (s == "rocm6.0") return TorchMode::Rocm60;
    if (s == "rocm5.7") return TorchMode::Rocm57;
    if (s == "rocm5.6") return TorchMode::Rocm56;
    if (s == "rocm5.5") return TorchMode::Rocm55;
    if (s == "rocm5.4.2") return TorchMode::Rocm542;
    if (s == "rocm5.4") return TorchMode::Rocm54;
    if (s == "rocm5.3") return TorchMode::Rocm53;
    if (s == "rocm5.2") return TorchMode::Rocm52;
    if (s == "rocm5.1.1") return TorchMode::Rocm511;
    if (s == "rocm4.2") return TorchMode::Rocm42;
    if (s == "rocm4.1") return TorchMode::Rocm41;
    if (s == "rocm4.0.1") return TorchMode::Rocm401;
    if (s == "xpu") return TorchMode::Xpu;
    return std::nullopt;
}

std::optional<TorchBackend> torch_mode_to_backend(TorchMode mode) noexcept {
    if (mode == TorchMode::Auto) return std::nullopt;
    return parse_torch_backend(torch_mode_to_string(mode));
}

} // namespace yv::torch
