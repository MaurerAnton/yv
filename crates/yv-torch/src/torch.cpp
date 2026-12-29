#include "yv/torch.hpp"

#include "yv/unix.hpp"

#include <array>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace yv::torch {

// ============================================================
// AmdGpuArchitecture
// ============================================================

std::string_view amd_gpu_architecture_to_string(AmdGpuArchitecture arch) noexcept {
    switch (arch) {
        case AmdGpuArchitecture::Gfx900:  return "gfx900";
        case AmdGpuArchitecture::Gfx906:  return "gfx906";
        case AmdGpuArchitecture::Gfx908:  return "gfx908";
        case AmdGpuArchitecture::Gfx90a:  return "gfx90a";
        case AmdGpuArchitecture::Gfx942:  return "gfx942";
        case AmdGpuArchitecture::Gfx950:  return "gfx950";
        case AmdGpuArchitecture::Gfx1030: return "gfx1030";
        case AmdGpuArchitecture::Gfx1100: return "gfx1100";
        case AmdGpuArchitecture::Gfx1101: return "gfx1101";
        case AmdGpuArchitecture::Gfx1102: return "gfx1102";
        case AmdGpuArchitecture::Gfx1150: return "gfx1150";
        case AmdGpuArchitecture::Gfx1151: return "gfx1151";
        case AmdGpuArchitecture::Gfx1200: return "gfx1200";
        case AmdGpuArchitecture::Gfx1201: return "gfx1201";
    }
    return "gfx900";
}

std::optional<AmdGpuArchitecture> parse_amd_gpu_architecture(std::string_view s) noexcept {
    if (s == "gfx900")  return AmdGpuArchitecture::Gfx900;
    if (s == "gfx906")  return AmdGpuArchitecture::Gfx906;
    if (s == "gfx908")  return AmdGpuArchitecture::Gfx908;
    if (s == "gfx90a")  return AmdGpuArchitecture::Gfx90a;
    if (s == "gfx942")  return AmdGpuArchitecture::Gfx942;
    if (s == "gfx950")  return AmdGpuArchitecture::Gfx950;
    if (s == "gfx1030") return AmdGpuArchitecture::Gfx1030;
    if (s == "gfx1100") return AmdGpuArchitecture::Gfx1100;
    if (s == "gfx1101") return AmdGpuArchitecture::Gfx1101;
    if (s == "gfx1102") return AmdGpuArchitecture::Gfx1102;
    if (s == "gfx1150") return AmdGpuArchitecture::Gfx1150;
    if (s == "gfx1151") return AmdGpuArchitecture::Gfx1151;
    if (s == "gfx1200") return AmdGpuArchitecture::Gfx1200;
    if (s == "gfx1201") return AmdGpuArchitecture::Gfx1201;
    return std::nullopt;
}

// ============================================================
// Accelerator
// ============================================================

Accelerator Accelerator::cuda_with_driver(const yv::Version& ver) {
    Accelerator a;
    a.kind = AcceleratorKind::Cuda;
    a.major = static_cast<int>(ver.release().empty() ? 0 : ver.release()[0]);
    a.minor = static_cast<int>(ver.release().size() > 1 ? ver.release()[1] : 0);
    a.driver_version = ver;
    return a;
}

std::string Accelerator::to_string() const {
    switch (kind) {
        case AcceleratorKind::Cpu:  return "CPU";
        case AcceleratorKind::Cuda:
            return driver_version ? ("CUDA " + driver_version->to_string())
                                  : ("CUDA " + std::to_string(major) + "." + std::to_string(minor));
        case AcceleratorKind::Rocm:
            return "ROCm " + std::to_string(major) + "." + std::to_string(minor);
        case AcceleratorKind::Amd:
            return "AMD " + std::string(amd_gpu_architecture_to_string(amd_gpu_architecture));
        case AcceleratorKind::Xpu:
            return "Intel GPU (XPU)";
    }
    return "CPU";
}

namespace {

std::optional<yv::Version> read_nvidia_smi_driver() {
    yv::unix_util::SubprocessOptions opts;
    opts.timeout_ms = 5000;
    const auto res = yv::unix_util::run_subprocess(
        {"nvidia-smi", "--query-gpu=driver_version", "--format=csv,noheader"}, opts);
    if (!res.ok()) return std::nullopt;
    return NvidiaGpu::parse_nvidia_smi_driver_version(res.stdout_str);
}

bool has_intel_gpu_via_sysfs() {
    namespace fs = std::filesystem;
    const fs::path base("/sys/bus/pci/devices");
    std::error_code ec;
    if (!fs::exists(base, ec) || ec) return false;
    for (const auto& entry : fs::directory_iterator(base, ec)) {
        if (ec) break;
        std::ifstream cls_file(entry.path() / "class");
        std::ifstream ven_file(entry.path() / "vendor");
        if (!cls_file || !ven_file) continue;
        std::string cls_str, ven_str;
        std::getline(cls_file, cls_str);
        std::getline(ven_file, ven_str);
        try {
            const auto parse_hex = [](std::string s) -> std::uint32_t {
                const auto pos = s.find_first_not_of(" \t\r\n");
                if (pos == std::string::npos) return 0;
                s = s.substr(pos);
                if (s.starts_with("0x") || s.starts_with("0X")) s = s.substr(2);
                return static_cast<std::uint32_t>(std::stoul(s, nullptr, 16));
            };
            const std::uint32_t pci_class = parse_hex(cls_str);
            const std::uint32_t pci_vendor = parse_hex(ven_str);
            if ((pci_class & 0x00ff0000u) == 0x00030000u && pci_vendor == 0x8086u) {
                return true;
            }
        } catch (...) {
            continue;
        }
    }
    return false;
}

} // namespace

std::optional<Accelerator> Accelerator::detect(
    const std::optional<yv::Version>& cuda_driver_version,
    const std::optional<AmdGpuArchitecture>& amd_gpu_architecture) {
    if (cuda_driver_version.has_value()) {
        return Accelerator::cuda_with_driver(*cuda_driver_version);
    }
    if (amd_gpu_architecture.has_value()) {
        return Accelerator::amd(*amd_gpu_architecture);
    }
    if (auto driver = NvidiaGpu::detect_driver_version()) {
        return Accelerator::cuda_with_driver(*driver);
    }
    // Опрос rocm_agent_enumerator через безопасный запуск подпроцесса.
    {
        yv::unix_util::SubprocessOptions opts;
        opts.timeout_ms = 5000;
        const auto res = yv::unix_util::run_subprocess({"rocm_agent_enumerator"}, opts);
        if (res.ok()) {
            std::istringstream ss(res.stdout_str);
            std::string line;
            std::optional<AmdGpuArchitecture> best;
            while (std::getline(ss, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
                    line.pop_back();
                }
                std::size_t start = 0;
                while (start < line.size() && (line[start] == ' ' || line[start] == '\t')) ++start;
                if (auto arch = parse_amd_gpu_architecture(std::string_view(line).substr(start))) {
                    if (!best.has_value() || static_cast<int>(*arch) < static_cast<int>(*best)) {
                        best = *arch;
                    }
                }
            }
            if (best.has_value()) {
                return Accelerator::amd(*best);
            }
        }
    }
    // Проверка Intel GPU через /sys/bus/pci/devices.
    if (has_intel_gpu_via_sysfs()) {
        return Accelerator::xpu();
    }
    return std::nullopt;
}

std::optional<Accelerator> detect_accelerator(
    const std::optional<yv::Version>& cuda_driver_version,
    const std::optional<AmdGpuArchitecture>& amd_gpu_architecture) {
    return Accelerator::detect(cuda_driver_version, amd_gpu_architecture);
}

// ============================================================
// NvidiaGpu
// ============================================================

std::optional<yv::Version> NvidiaGpu::parse_proc_driver_nvidia_version(std::string_view content) {
    const auto pos = content.find("  ");
    if (pos == std::string_view::npos) return std::nullopt;
    std::string_view rest = content.substr(pos + 2);
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t' || rest.front() == '\r' || rest.front() == '\n')) {
        rest.remove_prefix(1);
    }
    const auto end = rest.find_first_of(" \t\r\n");
    const auto token = end == std::string_view::npos ? rest : rest.substr(0, end);
    return yv::Version::try_parse(token);
}

std::optional<yv::Version> NvidiaGpu::parse_nvidia_smi_driver_version(std::string_view output) {
    const auto nl = output.find('\n');
    std::string_view first = nl == std::string_view::npos ? output : output.substr(0, nl);
    while (!first.empty() && (first.back() == '\r' || first.back() == ' ' || first.back() == '\t')) {
        first.remove_suffix(1);
    }
    std::size_t start = 0;
    while (start < first.size() && (first[start] == ' ' || first[start] == '\t')) ++start;
    first.remove_prefix(start);
    if (first.empty()) return std::nullopt;
    return yv::Version::try_parse(first);
}

std::optional<yv::Version> NvidiaGpu::detect_driver_version() {
    // 1. /sys/module/nvidia/version
    {
        std::ifstream f("/sys/module/nvidia/version");
        if (f) {
            std::string content;
            std::getline(f, content);
            while (!content.empty() && (content.back() == '\r' || content.back() == ' ' || content.back() == '\t')) {
                content.pop_back();
            }
            if (auto v = yv::Version::try_parse(content)) return v;
        }
    }
    // 2. /proc/driver/nvidia/version
    {
        std::ifstream f("/proc/driver/nvidia/version");
        if (f) {
            std::ostringstream ss;
            ss << f.rdbuf();
            if (auto v = parse_proc_driver_nvidia_version(ss.str())) return v;
        }
    }
    // 3. nvidia-smi
    return read_nvidia_smi_driver();
}

} // namespace yv::torch
