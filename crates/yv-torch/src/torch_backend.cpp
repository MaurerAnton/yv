#include "yv/torch.hpp"
#include <string>

namespace yv::torch {

// ============================================================
// TorchBackend / IndexUrl
// ============================================================

const yv::dist::IndexUrl& torch_backend_index_url(TorchBackend backend) {
    static const yv::dist::IndexUrl kCpu = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cpu");
    static const yv::dist::IndexUrl kCu132 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu132");
    static const yv::dist::IndexUrl kCu130 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu130");
    static const yv::dist::IndexUrl kCu129 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu129");
    static const yv::dist::IndexUrl kCu128 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu128");
    static const yv::dist::IndexUrl kCu126 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu126");
    static const yv::dist::IndexUrl kCu125 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu125");
    static const yv::dist::IndexUrl kCu124 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu124");
    static const yv::dist::IndexUrl kCu123 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu123");
    static const yv::dist::IndexUrl kCu122 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu122");
    static const yv::dist::IndexUrl kCu121 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu121");
    static const yv::dist::IndexUrl kCu120 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu120");
    static const yv::dist::IndexUrl kCu118 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu118");
    static const yv::dist::IndexUrl kCu117 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu117");
    static const yv::dist::IndexUrl kCu116 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu116");
    static const yv::dist::IndexUrl kCu115 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu115");
    static const yv::dist::IndexUrl kCu114 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu114");
    static const yv::dist::IndexUrl kCu113 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu113");
    static const yv::dist::IndexUrl kCu112 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu112");
    static const yv::dist::IndexUrl kCu111 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu111");
    static const yv::dist::IndexUrl kCu110 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu110");
    static const yv::dist::IndexUrl kCu102 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu102");
    static const yv::dist::IndexUrl kCu101 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu101");
    static const yv::dist::IndexUrl kCu100 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu100");
    static const yv::dist::IndexUrl kCu92 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu92");
    static const yv::dist::IndexUrl kCu91 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu91");
    static const yv::dist::IndexUrl kCu90 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu90");
    static const yv::dist::IndexUrl kCu80 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/cu80");
    static const yv::dist::IndexUrl kRocm72 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm7.2");
    static const yv::dist::IndexUrl kRocm71 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm7.1");
    static const yv::dist::IndexUrl kRocm70 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm7.0");
    static const yv::dist::IndexUrl kRocm64 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm6.4");
    static const yv::dist::IndexUrl kRocm63 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm6.3");
    static const yv::dist::IndexUrl kRocm624 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm6.2.4");
    static const yv::dist::IndexUrl kRocm62 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm6.2");
    static const yv::dist::IndexUrl kRocm61 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm6.1");
    static const yv::dist::IndexUrl kRocm60 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm6.0");
    static const yv::dist::IndexUrl kRocm57 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm5.7");
    static const yv::dist::IndexUrl kRocm56 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm5.6");
    static const yv::dist::IndexUrl kRocm55 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm5.5");
    static const yv::dist::IndexUrl kRocm542 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm5.4.2");
    static const yv::dist::IndexUrl kRocm54 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm5.4");
    static const yv::dist::IndexUrl kRocm53 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm5.3");
    static const yv::dist::IndexUrl kRocm52 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm5.2");
    static const yv::dist::IndexUrl kRocm511 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm5.1.1");
    static const yv::dist::IndexUrl kRocm42 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm4.2");
    static const yv::dist::IndexUrl kRocm41 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm4.1");
    static const yv::dist::IndexUrl kRocm401 = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/rocm4.0.1");
    static const yv::dist::IndexUrl kXpu = yv::dist::IndexUrl::parse("https://download.pytorch.org/whl/xpu");

    switch (backend) {
        case TorchBackend::Cpu: return kCpu;
        case TorchBackend::Cu132: return kCu132;
        case TorchBackend::Cu130: return kCu130;
        case TorchBackend::Cu129: return kCu129;
        case TorchBackend::Cu128: return kCu128;
        case TorchBackend::Cu126: return kCu126;
        case TorchBackend::Cu125: return kCu125;
        case TorchBackend::Cu124: return kCu124;
        case TorchBackend::Cu123: return kCu123;
        case TorchBackend::Cu122: return kCu122;
        case TorchBackend::Cu121: return kCu121;
        case TorchBackend::Cu120: return kCu120;
        case TorchBackend::Cu118: return kCu118;
        case TorchBackend::Cu117: return kCu117;
        case TorchBackend::Cu116: return kCu116;
        case TorchBackend::Cu115: return kCu115;
        case TorchBackend::Cu114: return kCu114;
        case TorchBackend::Cu113: return kCu113;
        case TorchBackend::Cu112: return kCu112;
        case TorchBackend::Cu111: return kCu111;
        case TorchBackend::Cu110: return kCu110;
        case TorchBackend::Cu102: return kCu102;
        case TorchBackend::Cu101: return kCu101;
        case TorchBackend::Cu100: return kCu100;
        case TorchBackend::Cu92: return kCu92;
        case TorchBackend::Cu91: return kCu91;
        case TorchBackend::Cu90: return kCu90;
        case TorchBackend::Cu80: return kCu80;
        case TorchBackend::Rocm72: return kRocm72;
        case TorchBackend::Rocm71: return kRocm71;
        case TorchBackend::Rocm70: return kRocm70;
        case TorchBackend::Rocm64: return kRocm64;
        case TorchBackend::Rocm63: return kRocm63;
        case TorchBackend::Rocm624: return kRocm624;
        case TorchBackend::Rocm62: return kRocm62;
        case TorchBackend::Rocm61: return kRocm61;
        case TorchBackend::Rocm60: return kRocm60;
        case TorchBackend::Rocm57: return kRocm57;
        case TorchBackend::Rocm56: return kRocm56;
        case TorchBackend::Rocm55: return kRocm55;
        case TorchBackend::Rocm542: return kRocm542;
        case TorchBackend::Rocm54: return kRocm54;
        case TorchBackend::Rocm53: return kRocm53;
        case TorchBackend::Rocm52: return kRocm52;
        case TorchBackend::Rocm511: return kRocm511;
        case TorchBackend::Rocm42: return kRocm42;
        case TorchBackend::Rocm41: return kRocm41;
        case TorchBackend::Rocm401: return kRocm401;
        case TorchBackend::Xpu: return kXpu;
    }
    return kCpu;
}

std::string_view torch_backend_to_string(TorchBackend backend) noexcept {
    switch (backend) {
        case TorchBackend::Cpu: return "cpu";
        case TorchBackend::Cu132: return "cu132";
        case TorchBackend::Cu130: return "cu130";
        case TorchBackend::Cu129: return "cu129";
        case TorchBackend::Cu128: return "cu128";
        case TorchBackend::Cu126: return "cu126";
        case TorchBackend::Cu125: return "cu125";
        case TorchBackend::Cu124: return "cu124";
        case TorchBackend::Cu123: return "cu123";
        case TorchBackend::Cu122: return "cu122";
        case TorchBackend::Cu121: return "cu121";
        case TorchBackend::Cu120: return "cu120";
        case TorchBackend::Cu118: return "cu118";
        case TorchBackend::Cu117: return "cu117";
        case TorchBackend::Cu116: return "cu116";
        case TorchBackend::Cu115: return "cu115";
        case TorchBackend::Cu114: return "cu114";
        case TorchBackend::Cu113: return "cu113";
        case TorchBackend::Cu112: return "cu112";
        case TorchBackend::Cu111: return "cu111";
        case TorchBackend::Cu110: return "cu110";
        case TorchBackend::Cu102: return "cu102";
        case TorchBackend::Cu101: return "cu101";
        case TorchBackend::Cu100: return "cu100";
        case TorchBackend::Cu92: return "cu92";
        case TorchBackend::Cu91: return "cu91";
        case TorchBackend::Cu90: return "cu90";
        case TorchBackend::Cu80: return "cu80";
        case TorchBackend::Rocm72: return "rocm7.2";
        case TorchBackend::Rocm71: return "rocm7.1";
        case TorchBackend::Rocm70: return "rocm7.0";
        case TorchBackend::Rocm64: return "rocm6.4";
        case TorchBackend::Rocm63: return "rocm6.3";
        case TorchBackend::Rocm624: return "rocm6.2.4";
        case TorchBackend::Rocm62: return "rocm6.2";
        case TorchBackend::Rocm61: return "rocm6.1";
        case TorchBackend::Rocm60: return "rocm6.0";
        case TorchBackend::Rocm57: return "rocm5.7";
        case TorchBackend::Rocm56: return "rocm5.6";
        case TorchBackend::Rocm55: return "rocm5.5";
        case TorchBackend::Rocm542: return "rocm5.4.2";
        case TorchBackend::Rocm54: return "rocm5.4";
        case TorchBackend::Rocm53: return "rocm5.3";
        case TorchBackend::Rocm52: return "rocm5.2";
        case TorchBackend::Rocm511: return "rocm5.1.1";
        case TorchBackend::Rocm42: return "rocm4.2";
        case TorchBackend::Rocm41: return "rocm4.1";
        case TorchBackend::Rocm401: return "rocm4.0.1";
        case TorchBackend::Xpu: return "xpu";
    }
    return "cpu";
}

std::optional<TorchBackend> parse_torch_backend(std::string_view s) noexcept {
    if (s == "cpu") return TorchBackend::Cpu;
    if (s == "cu132") return TorchBackend::Cu132;
    if (s == "cu130") return TorchBackend::Cu130;
    if (s == "cu129") return TorchBackend::Cu129;
    if (s == "cu128") return TorchBackend::Cu128;
    if (s == "cu126") return TorchBackend::Cu126;
    if (s == "cu125") return TorchBackend::Cu125;
    if (s == "cu124") return TorchBackend::Cu124;
    if (s == "cu123") return TorchBackend::Cu123;
    if (s == "cu122") return TorchBackend::Cu122;
    if (s == "cu121") return TorchBackend::Cu121;
    if (s == "cu120") return TorchBackend::Cu120;
    if (s == "cu118") return TorchBackend::Cu118;
    if (s == "cu117") return TorchBackend::Cu117;
    if (s == "cu116") return TorchBackend::Cu116;
    if (s == "cu115") return TorchBackend::Cu115;
    if (s == "cu114") return TorchBackend::Cu114;
    if (s == "cu113") return TorchBackend::Cu113;
    if (s == "cu112") return TorchBackend::Cu112;
    if (s == "cu111") return TorchBackend::Cu111;
    if (s == "cu110") return TorchBackend::Cu110;
    if (s == "cu102") return TorchBackend::Cu102;
    if (s == "cu101") return TorchBackend::Cu101;
    if (s == "cu100") return TorchBackend::Cu100;
    if (s == "cu92") return TorchBackend::Cu92;
    if (s == "cu91") return TorchBackend::Cu91;
    if (s == "cu90") return TorchBackend::Cu90;
    if (s == "cu80") return TorchBackend::Cu80;
    if (s == "rocm7.2") return TorchBackend::Rocm72;
    if (s == "rocm7.1") return TorchBackend::Rocm71;
    if (s == "rocm7.0") return TorchBackend::Rocm70;
    if (s == "rocm6.4") return TorchBackend::Rocm64;
    if (s == "rocm6.3") return TorchBackend::Rocm63;
    if (s == "rocm6.2.4") return TorchBackend::Rocm624;
    if (s == "rocm6.2") return TorchBackend::Rocm62;
    if (s == "rocm6.1") return TorchBackend::Rocm61;
    if (s == "rocm6.0") return TorchBackend::Rocm60;
    if (s == "rocm5.7") return TorchBackend::Rocm57;
    if (s == "rocm5.6") return TorchBackend::Rocm56;
    if (s == "rocm5.5") return TorchBackend::Rocm55;
    if (s == "rocm5.4.2") return TorchBackend::Rocm542;
    if (s == "rocm5.4") return TorchBackend::Rocm54;
    if (s == "rocm5.3") return TorchBackend::Rocm53;
    if (s == "rocm5.2") return TorchBackend::Rocm52;
    if (s == "rocm5.1.1") return TorchBackend::Rocm511;
    if (s == "rocm4.2") return TorchBackend::Rocm42;
    if (s == "rocm4.1") return TorchBackend::Rocm41;
    if (s == "rocm4.0.1") return TorchBackend::Rocm401;
    if (s == "xpu") return TorchBackend::Xpu;
    return std::nullopt;
}

std::optional<TorchBackend> torch_backend_from_index(const yv::dist::IndexUrl& index) {
    const auto& url = index.url();
    const std::string prefix = "https://download.pytorch.org/whl/";
    if (!url.starts_with(prefix)) return std::nullopt;
    std::string_view rest = std::string_view(url).substr(prefix.size());
    const auto slash = rest.find('/');
    if (slash != std::string_view::npos) rest = rest.substr(0, slash);
    return parse_torch_backend(rest);
}

std::optional<TorchBackend> torch_backend_from_index(const yv::DisplaySafeUrl& index) {
    if (!index.host_str() || *index.host_str() != "download.pytorch.org") return std::nullopt;
    std::string_view raw = index.raw();
    const std::string prefix = "https://download.pytorch.org/whl/";
    if (!raw.starts_with(prefix)) return std::nullopt;
    std::string_view rest = raw.substr(prefix.size());
    const auto slash = rest.find('/');
    if (slash != std::string_view::npos) rest = rest.substr(0, slash);
    return parse_torch_backend(rest);
}

std::optional<yv::Version> torch_backend_cuda_version(TorchBackend backend) {
    switch (backend) {
        case TorchBackend::Cu132: return yv::Version({13, 2});
        case TorchBackend::Cu130: return yv::Version({13, 0});
        case TorchBackend::Cu129: return yv::Version({12, 9});
        case TorchBackend::Cu128: return yv::Version({12, 8});
        case TorchBackend::Cu126: return yv::Version({12, 6});
        case TorchBackend::Cu125: return yv::Version({12, 5});
        case TorchBackend::Cu124: return yv::Version({12, 4});
        case TorchBackend::Cu123: return yv::Version({12, 3});
        case TorchBackend::Cu122: return yv::Version({12, 2});
        case TorchBackend::Cu121: return yv::Version({12, 1});
        case TorchBackend::Cu120: return yv::Version({12, 0});
        case TorchBackend::Cu118: return yv::Version({11, 8});
        case TorchBackend::Cu117: return yv::Version({11, 7});
        case TorchBackend::Cu116: return yv::Version({11, 6});
        case TorchBackend::Cu115: return yv::Version({11, 5});
        case TorchBackend::Cu114: return yv::Version({11, 4});
        case TorchBackend::Cu113: return yv::Version({11, 3});
        case TorchBackend::Cu112: return yv::Version({11, 2});
        case TorchBackend::Cu111: return yv::Version({11, 1});
        case TorchBackend::Cu110: return yv::Version({11, 0});
        case TorchBackend::Cu102: return yv::Version({10, 2});
        case TorchBackend::Cu101: return yv::Version({10, 1});
        case TorchBackend::Cu100: return yv::Version({10, 0});
        case TorchBackend::Cu92: return yv::Version({9, 2});
        case TorchBackend::Cu91: return yv::Version({9, 1});
        case TorchBackend::Cu90: return yv::Version({9, 0});
        case TorchBackend::Cu80: return yv::Version({8, 0});
        default: return std::nullopt;
    }
}

std::optional<yv::Version> torch_backend_rocm_version(TorchBackend backend) {
    switch (backend) {
        case TorchBackend::Rocm72: return yv::Version({7, 2});
        case TorchBackend::Rocm71: return yv::Version({7, 1});
        case TorchBackend::Rocm70: return yv::Version({7, 0});
        case TorchBackend::Rocm64: return yv::Version({6, 4});
        case TorchBackend::Rocm63: return yv::Version({6, 3});
        case TorchBackend::Rocm624: return yv::Version({6, 2, 4});
        case TorchBackend::Rocm62: return yv::Version({6, 2});
        case TorchBackend::Rocm61: return yv::Version({6, 1});
        case TorchBackend::Rocm60: return yv::Version({6, 0});
        case TorchBackend::Rocm57: return yv::Version({5, 7});
        case TorchBackend::Rocm56: return yv::Version({5, 6});
        case TorchBackend::Rocm55: return yv::Version({5, 5});
        case TorchBackend::Rocm542: return yv::Version({5, 4, 2});
        case TorchBackend::Rocm54: return yv::Version({5, 4});
        case TorchBackend::Rocm53: return yv::Version({5, 3});
        case TorchBackend::Rocm52: return yv::Version({5, 2});
        case TorchBackend::Rocm511: return yv::Version({5, 1, 1});
        case TorchBackend::Rocm42: return yv::Version({4, 2});
        case TorchBackend::Rocm41: return yv::Version({4, 1});
        case TorchBackend::Rocm401: return yv::Version({4, 0, 1});
        default: return std::nullopt;
    }
}

} // namespace yv::torch
