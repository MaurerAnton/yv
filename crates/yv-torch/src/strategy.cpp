#include "yv/torch.hpp"

#include "yv/unix.hpp"

#include <array>
#include <utility>

namespace yv::torch {

namespace {

// ============================================================
// Таблицы драйверов CUDA (паритет с uv-torch backend.rs)
// ============================================================

struct CudaDriverRequirement {
    TorchBackend backend;
    yv::Version min_driver;
};

const std::array<CudaDriverRequirement, 27>& linux_cuda_drivers() {
    static const std::array<CudaDriverRequirement, 27> table = {{
        // Таблица 2 из release notes CUDA Toolkit
        {TorchBackend::Cu132, yv::Version({580})},
        {TorchBackend::Cu130, yv::Version({580})},
        {TorchBackend::Cu129, yv::Version({525, 60, 13})},
        {TorchBackend::Cu128, yv::Version({525, 60, 13})},
        {TorchBackend::Cu126, yv::Version({525, 60, 13})},
        {TorchBackend::Cu125, yv::Version({525, 60, 13})},
        {TorchBackend::Cu124, yv::Version({525, 60, 13})},
        {TorchBackend::Cu123, yv::Version({525, 60, 13})},
        {TorchBackend::Cu122, yv::Version({525, 60, 13})},
        {TorchBackend::Cu121, yv::Version({525, 60, 13})},
        {TorchBackend::Cu120, yv::Version({525, 60, 13})},
        // Таблица 2 для CUDA 11.8
        {TorchBackend::Cu118, yv::Version({450, 80, 2})},
        {TorchBackend::Cu117, yv::Version({450, 80, 2})},
        {TorchBackend::Cu116, yv::Version({450, 80, 2})},
        {TorchBackend::Cu115, yv::Version({450, 80, 2})},
        {TorchBackend::Cu114, yv::Version({450, 80, 2})},
        {TorchBackend::Cu113, yv::Version({450, 80, 2})},
        {TorchBackend::Cu112, yv::Version({450, 80, 2})},
        {TorchBackend::Cu111, yv::Version({450, 80, 2})},
        {TorchBackend::Cu110, yv::Version({450, 36, 6})},
        // Таблица 1 для CUDA 10.2
        {TorchBackend::Cu102, yv::Version({440, 33})},
        {TorchBackend::Cu101, yv::Version({418, 39})},
        {TorchBackend::Cu100, yv::Version({410, 48})},
        {TorchBackend::Cu92, yv::Version({396, 26})},
        {TorchBackend::Cu91, yv::Version({390, 46})},
        {TorchBackend::Cu90, yv::Version({384, 81})},
        {TorchBackend::Cu80, yv::Version({375, 26})},
    }};
    return table;
}

const std::array<CudaDriverRequirement, 27>& windows_cuda_versions() {
    static const std::array<CudaDriverRequirement, 27> table = {{
        {TorchBackend::Cu132, yv::Version({580})},
        {TorchBackend::Cu130, yv::Version({580})},
        {TorchBackend::Cu129, yv::Version({528, 33})},
        {TorchBackend::Cu128, yv::Version({528, 33})},
        {TorchBackend::Cu126, yv::Version({528, 33})},
        {TorchBackend::Cu125, yv::Version({528, 33})},
        {TorchBackend::Cu124, yv::Version({528, 33})},
        {TorchBackend::Cu123, yv::Version({528, 33})},
        {TorchBackend::Cu122, yv::Version({528, 33})},
        {TorchBackend::Cu121, yv::Version({528, 33})},
        {TorchBackend::Cu120, yv::Version({528, 33})},
        {TorchBackend::Cu118, yv::Version({452, 39})},
        {TorchBackend::Cu117, yv::Version({452, 39})},
        {TorchBackend::Cu116, yv::Version({452, 39})},
        {TorchBackend::Cu115, yv::Version({452, 39})},
        {TorchBackend::Cu114, yv::Version({452, 39})},
        {TorchBackend::Cu113, yv::Version({452, 39})},
        {TorchBackend::Cu112, yv::Version({452, 39})},
        {TorchBackend::Cu111, yv::Version({452, 39})},
        {TorchBackend::Cu110, yv::Version({451, 22})},
        {TorchBackend::Cu102, yv::Version({441, 22})},
        {TorchBackend::Cu101, yv::Version({418, 96})},
        {TorchBackend::Cu100, yv::Version({411, 31})},
        {TorchBackend::Cu92, yv::Version({398, 26})},
        {TorchBackend::Cu91, yv::Version({391, 29})},
        {TorchBackend::Cu90, yv::Version({385, 54})},
        {TorchBackend::Cu80, yv::Version({376, 51})},
    }};
    return table;
}

struct AmdDriverRequirement {
    TorchBackend backend;
    AmdGpuArchitecture arch;
};

// Полная таблица 93 пар (ROCm-бэкенд, архитектура AMD GPU) из upstream.
const std::array<AmdDriverRequirement, 93>& linux_amd_gpu_drivers() {
    using A = AmdGpuArchitecture;
    using B = TorchBackend;
    static const std::array<AmdDriverRequirement, 93> table = {{
        // ROCm 7.2 (14)
        {B::Rocm72, A::Gfx900}, {B::Rocm72, A::Gfx906}, {B::Rocm72, A::Gfx908},
        {B::Rocm72, A::Gfx90a}, {B::Rocm72, A::Gfx942}, {B::Rocm72, A::Gfx950},
        {B::Rocm72, A::Gfx1030}, {B::Rocm72, A::Gfx1100}, {B::Rocm72, A::Gfx1101},
        {B::Rocm72, A::Gfx1102}, {B::Rocm72, A::Gfx1150}, {B::Rocm72, A::Gfx1151},
        {B::Rocm72, A::Gfx1200}, {B::Rocm72, A::Gfx1201},
        // ROCm 7.1 (12)
        {B::Rocm71, A::Gfx900}, {B::Rocm71, A::Gfx906}, {B::Rocm71, A::Gfx908},
        {B::Rocm71, A::Gfx90a}, {B::Rocm71, A::Gfx942}, {B::Rocm71, A::Gfx950},
        {B::Rocm71, A::Gfx1030}, {B::Rocm71, A::Gfx1100}, {B::Rocm71, A::Gfx1101},
        {B::Rocm71, A::Gfx1102}, {B::Rocm71, A::Gfx1200}, {B::Rocm71, A::Gfx1201},
        // ROCm 7.0 (12)
        {B::Rocm70, A::Gfx900}, {B::Rocm70, A::Gfx906}, {B::Rocm70, A::Gfx908},
        {B::Rocm70, A::Gfx90a}, {B::Rocm70, A::Gfx942}, {B::Rocm70, A::Gfx950},
        {B::Rocm70, A::Gfx1030}, {B::Rocm70, A::Gfx1100}, {B::Rocm70, A::Gfx1101},
        {B::Rocm70, A::Gfx1102}, {B::Rocm70, A::Gfx1200}, {B::Rocm70, A::Gfx1201},
        // ROCm 6.4 (11)
        {B::Rocm64, A::Gfx900}, {B::Rocm64, A::Gfx906}, {B::Rocm64, A::Gfx908},
        {B::Rocm64, A::Gfx90a}, {B::Rocm64, A::Gfx942}, {B::Rocm64, A::Gfx1030},
        {B::Rocm64, A::Gfx1100}, {B::Rocm64, A::Gfx1101}, {B::Rocm64, A::Gfx1102},
        {B::Rocm64, A::Gfx1200}, {B::Rocm64, A::Gfx1201},
        // ROCm 6.3 (11)
        {B::Rocm63, A::Gfx900}, {B::Rocm63, A::Gfx906}, {B::Rocm63, A::Gfx908},
        {B::Rocm63, A::Gfx90a}, {B::Rocm63, A::Gfx942}, {B::Rocm63, A::Gfx1030},
        {B::Rocm63, A::Gfx1100}, {B::Rocm63, A::Gfx1101}, {B::Rocm63, A::Gfx1102},
        {B::Rocm63, A::Gfx1200}, {B::Rocm63, A::Gfx1201},
        // ROCm 6.2.4 (11)
        {B::Rocm624, A::Gfx900}, {B::Rocm624, A::Gfx906}, {B::Rocm624, A::Gfx908},
        {B::Rocm624, A::Gfx90a}, {B::Rocm624, A::Gfx942}, {B::Rocm624, A::Gfx1030},
        {B::Rocm624, A::Gfx1100}, {B::Rocm624, A::Gfx1101}, {B::Rocm624, A::Gfx1102},
        {B::Rocm624, A::Gfx1200}, {B::Rocm624, A::Gfx1201},
        // ROCm 6.2 (7)
        {B::Rocm62, A::Gfx900}, {B::Rocm62, A::Gfx906}, {B::Rocm62, A::Gfx908},
        {B::Rocm62, A::Gfx90a}, {B::Rocm62, A::Gfx1030}, {B::Rocm62, A::Gfx1100},
        {B::Rocm62, A::Gfx942},
        // ROCm 6.1 (8)
        {B::Rocm61, A::Gfx900}, {B::Rocm61, A::Gfx906}, {B::Rocm61, A::Gfx908},
        {B::Rocm61, A::Gfx90a}, {B::Rocm61, A::Gfx942}, {B::Rocm61, A::Gfx1030},
        {B::Rocm61, A::Gfx1100}, {B::Rocm61, A::Gfx1101},
        // ROCm 6.0 (7)
        {B::Rocm60, A::Gfx900}, {B::Rocm60, A::Gfx906}, {B::Rocm60, A::Gfx908},
        {B::Rocm60, A::Gfx90a}, {B::Rocm60, A::Gfx1030}, {B::Rocm60, A::Gfx1100},
        {B::Rocm60, A::Gfx942},
    }};
    return table;
}

} // namespace

// ============================================================
// TorchSource
// ============================================================

const yv::dist::IndexUrl& TorchSource::index_url(TorchBackend backend) {
    return torch_backend_index_url(backend);
}

std::optional<yv::dist::IndexUrl> TorchSource::cuda_index_url(int major, int minor) {
    const std::string id = "cu" + std::to_string(major) + std::to_string(minor);
    if (auto backend = parse_torch_backend(id)) {
        if (torch_backend_cuda_version(*backend).has_value()) {
            return torch_backend_index_url(*backend);
        }
    }
    return std::nullopt;
}

std::optional<yv::dist::IndexUrl> TorchSource::rocm_index_url(int major, int minor) {
    const std::string id = "rocm" + std::to_string(major) + "." + std::to_string(minor);
    if (auto backend = parse_torch_backend(id)) {
        if (torch_backend_rocm_version(*backend).has_value()) {
            return torch_backend_index_url(*backend);
        }
    }
    return std::nullopt;
}

std::vector<yv::dist::IndexUrl> TorchSource::index_urls_for(const TorchStrategy& strategy) {
    return strategy.index_urls();
}

// ============================================================
// TorchStrategy
// ============================================================

TorchStrategy TorchStrategy::from_mode(
    TorchMode mode,
    const yv::tags::Os& os,
    const std::optional<yv::Version>& cuda_driver_version,
    const std::optional<AmdGpuArchitecture>& amd_gpu_architecture) {
    TorchStrategy s;
    if (mode == TorchMode::Auto) {
        auto acc = Accelerator::detect(cuda_driver_version, amd_gpu_architecture);
        if (!acc.has_value()) {
            s.kind = Kind::Backend;
            s.os = os;
            s.backend = TorchBackend::Cpu;
            return s;
        }
        if (acc->kind == AcceleratorKind::Cuda) {
            s.kind = Kind::Cuda;
            s.os = os;
            s.driver_version = acc->driver_version.value_or(yv::Version({0}));
            return s;
        }
        if (acc->kind == AcceleratorKind::Amd || acc->kind == AcceleratorKind::Rocm) {
            s.kind = Kind::Amd;
            s.os = os;
            s.gpu_architecture = acc->amd_gpu_architecture;
            return s;
        }
        if (acc->kind == AcceleratorKind::Xpu) {
            s.kind = Kind::Xpu;
            s.os = os;
            return s;
        }
        s.kind = Kind::Backend;
        s.os = os;
        s.backend = TorchBackend::Cpu;
        return s;
    }
    s.kind = Kind::Backend;
    s.os = os;
    s.backend = torch_mode_to_backend(mode).value_or(TorchBackend::Cpu);
    return s;
}

TorchStrategy TorchStrategy::from_mode(TorchMode mode) {
    return from_mode(mode, yv::tags::Os::current());
}

bool TorchStrategy::applies_to(const yv::PackageName& package_name) const {
    return package_name.as_str() == "fbgemm-gpu" ||
           package_name.as_str() == "fbgemm-gpu-genai" ||
           package_name.as_str() == "pytorch-triton" ||
           package_name.as_str() == "pytorch-triton-rocm" ||
           package_name.as_str() == "pytorch-triton-xpu" ||
           package_name.as_str() == "torch" ||
           package_name.as_str() == "torch-tensorrt" ||
           package_name.as_str() == "torchao" ||
           package_name.as_str() == "torcharrow" ||
           package_name.as_str() == "torchaudio" ||
           package_name.as_str() == "torchcodec" ||
           package_name.as_str() == "torchcsprng" ||
           package_name.as_str() == "torchdistx" ||
           package_name.as_str() == "torchrec" ||
           package_name.as_str() == "torchserve" ||
           package_name.as_str() == "torchtext" ||
           package_name.as_str() == "torchtune" ||
           package_name.as_str() == "torchvision" ||
           package_name.as_str() == "triton" ||
           package_name.as_str() == "triton-rocm" ||
           package_name.as_str() == "triton-xpu" ||
           package_name.as_str() == "xformers";
}

bool TorchStrategy::has_system_dependency(const yv::PackageName& package_name) const {
    return package_name.as_str() == "deepspeed" ||
           package_name.as_str() == "fbgemm-gpu" ||
           package_name.as_str() == "fbgemm-gpu-genai" ||
           package_name.as_str() == "flash-attn" ||
           package_name.as_str() == "flash-attn-3" ||
           package_name.as_str() == "megablocks" ||
           package_name.as_str() == "natten" ||
           package_name.as_str() == "torch" ||
           package_name.as_str() == "torch-tensorrt" ||
           package_name.as_str() == "torchao" ||
           package_name.as_str() == "torcharrow" ||
           package_name.as_str() == "torchaudio" ||
           package_name.as_str() == "torchcodec" ||
           package_name.as_str() == "torchcsprng" ||
           package_name.as_str() == "torchdistx" ||
           package_name.as_str() == "torchrec" ||
           package_name.as_str() == "torchtext" ||
           package_name.as_str() == "torchtune" ||
           package_name.as_str() == "torchvision" ||
           package_name.as_str() == "vllm";
}

std::vector<yv::dist::IndexUrl> TorchStrategy::index_urls() const {
    std::vector<yv::dist::IndexUrl> urls;
    if (kind == Kind::Cuda) {
        const auto& table = (os.kind == yv::tags::Os::Kind::Windows)
                                ? windows_cuda_versions()
                                : linux_cuda_drivers();
        if (os.kind == yv::tags::Os::Kind::Manylinux ||
            os.kind == yv::tags::Os::Kind::Musllinux ||
            os.kind == yv::tags::Os::Kind::Windows) {
            for (const auto& [backend, min_ver] : table) {
                if (driver_version >= min_ver) {
                    urls.push_back(torch_backend_index_url(backend));
                }
            }
            urls.push_back(torch_backend_index_url(TorchBackend::Cpu));
        } else {
            urls.push_back(torch_backend_index_url(TorchBackend::Cpu));
        }
        return urls;
    }

    if (kind == Kind::Amd) {
        if (os.kind == yv::tags::Os::Kind::Manylinux ||
            os.kind == yv::tags::Os::Kind::Musllinux) {
            for (const auto& [backend, arch] : linux_amd_gpu_drivers()) {
                if (arch == gpu_architecture) {
                    urls.push_back(torch_backend_index_url(backend));
                }
            }
            urls.push_back(torch_backend_index_url(TorchBackend::Cpu));
        } else {
            urls.push_back(torch_backend_index_url(TorchBackend::Cpu));
        }
        return urls;
    }

    if (kind == Kind::Xpu) {
        if (os.kind == yv::tags::Os::Kind::Manylinux ||
            os.kind == yv::tags::Os::Kind::Windows) {
            urls.push_back(torch_backend_index_url(TorchBackend::Xpu));
        } else {
            urls.push_back(torch_backend_index_url(TorchBackend::Cpu));
        }
        return urls;
    }

    // Kind::Backend
    urls.push_back(torch_backend_index_url(backend));
    return urls;
}

// ============================================================
// Обратная совместимость: detect_cuda_version / torch_index_url
// ============================================================

std::optional<std::string> detect_cuda_version() {
    // Безопасный запуск nvcc --version без shell-интерполяции.
    yv::unix_util::SubprocessOptions opts;
    opts.timeout_ms = 5000;
    const auto res = yv::unix_util::run_subprocess({"nvcc", "--version"}, opts);
    if (res.ok()) {
        const auto pos = res.stdout_str.find("release ");
        if (pos != std::string::npos) {
            std::string ver = res.stdout_str.substr(pos + 8);
            const auto comma = ver.find(',');
            if (comma != std::string::npos) ver.resize(comma);
            const auto nl = ver.find_first_of("\r\n");
            if (nl != std::string::npos) ver.resize(nl);
            while (!ver.empty() && (ver.back() == ' ' || ver.back() == '\t')) ver.pop_back();
            if (!ver.empty()) return ver;
        }
    }
    // Запасной вариант: версия драйвера NVIDIA через NvidiaGpu.
    if (auto driver = NvidiaGpu::detect_driver_version()) {
        return driver->to_string();
    }
    return std::nullopt;
}

std::optional<std::string> torch_index_url() {
    if (auto version = detect_cuda_version()) {
        // Извлекаем major/minor из строки версии.
        yv::Version parsed({0});
        if (auto v = yv::Version::try_parse(*version)) {
            parsed = *v;
        }
        const int major = static_cast<int>(parsed.release().empty() ? 0 : parsed.release()[0]);
        const int minor = static_cast<int>(parsed.release().size() > 1 ? parsed.release()[1] : 0);
        if (auto url = TorchSource::cuda_index_url(major, minor)) {
            return url->to_string();
        }
    }
    return std::nullopt;
}

} // namespace yv::torch
