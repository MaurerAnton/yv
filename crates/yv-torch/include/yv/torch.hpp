#pragma once

// yv-torch: определение подходящего индекса PyTorch по ОС и ускорителю.
// Порт uv-torch (0.14.0): accelerator, nvidia, backend, TorchSource, TorchMode, TorchStrategy.

#include "yv/distribution_types/index.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/platform_tags.hpp"
#include "yv/redacted.hpp"

#include <compare>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace yv::torch {

// ============================================================
// Исключения
// ============================================================

struct AcceleratorError : std::runtime_error {
    enum class Kind : std::uint8_t {
        Io,
        Version,
        ParseInt,
        UnknownAmdGpuArchitecture,
    };

    Kind kind{Kind::Io};

    explicit AcceleratorError(const std::string& msg, Kind k = Kind::Io)
        : std::runtime_error(msg), kind(k) {}
};

// ============================================================
// AmdGpuArchitecture (accelerator.rs)
// ============================================================

enum class AmdGpuArchitecture : std::uint8_t {
    Gfx900,
    Gfx906,
    Gfx908,
    Gfx90a,
    Gfx942,
    Gfx950,
    Gfx1030,
    Gfx1100,
    Gfx1101,
    Gfx1102,
    Gfx1150,
    Gfx1151,
    Gfx1200,
    Gfx1201,
};

std::string_view amd_gpu_architecture_to_string(AmdGpuArchitecture arch) noexcept;
std::optional<AmdGpuArchitecture> parse_amd_gpu_architecture(std::string_view s) noexcept;

// ============================================================
// Accelerator (accelerator.rs + расширенное представление)
// ============================================================

enum class AcceleratorKind : std::uint8_t {
    Cpu,
    Cuda,
    Rocm,
    Amd,
    Xpu,
};

struct Accelerator {
    AcceleratorKind kind{AcceleratorKind::Cpu};
    int major{0};
    int minor{0};
    std::optional<yv::Version> driver_version;
    AmdGpuArchitecture amd_gpu_architecture{AmdGpuArchitecture::Gfx900};

    static Accelerator cpu() { return Accelerator{AcceleratorKind::Cpu, 0, 0, std::nullopt, AmdGpuArchitecture::Gfx900}; }
    static Accelerator cuda(int maj, int min) {
        return Accelerator{AcceleratorKind::Cuda, maj, min, std::nullopt, AmdGpuArchitecture::Gfx900};
    }
    static Accelerator cuda_with_driver(const yv::Version& ver);
    static Accelerator rocm(int maj, int min) {
        return Accelerator{AcceleratorKind::Rocm, maj, min, std::nullopt, AmdGpuArchitecture::Gfx900};
    }
    static Accelerator amd(AmdGpuArchitecture arch) {
        return Accelerator{AcceleratorKind::Amd, 0, 0, std::nullopt, arch};
    }
    static Accelerator xpu() {
        return Accelerator{AcceleratorKind::Xpu, 0, 0, std::nullopt, AmdGpuArchitecture::Gfx900};
    }

    /// Определить GPU-драйвер / архитектуру ускорителя на текущей системе.
    static std::optional<Accelerator> detect(
        const std::optional<yv::Version>& cuda_driver_version = std::nullopt,
        const std::optional<AmdGpuArchitecture>& amd_gpu_architecture = std::nullopt);

    [[nodiscard]] std::string to_string() const;
    bool operator==(const Accelerator&) const = default;
};

/// Свободная функция-обёртка (паритет с запросом API).
std::optional<Accelerator> detect_accelerator(
    const std::optional<yv::Version>& cuda_driver_version = std::nullopt,
    const std::optional<AmdGpuArchitecture>& amd_gpu_architecture = std::nullopt);

// ============================================================
// NvidiaGpu (nvidia.rs)
// ============================================================

struct NvidiaGpu {
    /// Разобрать версию драйвера из `/proc/driver/nvidia/version`.
    static std::optional<yv::Version> parse_proc_driver_nvidia_version(std::string_view content);
    /// Разобрать версию драйвера из вывода `nvidia-smi`.
    static std::optional<yv::Version> parse_nvidia_smi_driver_version(std::string_view output);
    /// Определить версию CUDA-драйвера NVIDIA безопасно (через безопасный подпроцесс).
    static std::optional<yv::Version> detect_driver_version();
};

// ============================================================
// TorchBackend (backend.rs)
// ============================================================

enum class TorchBackend : std::uint8_t {
    Cpu,
    Cu132,
    Cu130,
    Cu129,
    Cu128,
    Cu126,
    Cu125,
    Cu124,
    Cu123,
    Cu122,
    Cu121,
    Cu120,
    Cu118,
    Cu117,
    Cu116,
    Cu115,
    Cu114,
    Cu113,
    Cu112,
    Cu111,
    Cu110,
    Cu102,
    Cu101,
    Cu100,
    Cu92,
    Cu91,
    Cu90,
    Cu80,
    Rocm72,
    Rocm71,
    Rocm70,
    Rocm64,
    Rocm63,
    Rocm624,
    Rocm62,
    Rocm61,
    Rocm60,
    Rocm57,
    Rocm56,
    Rocm55,
    Rocm542,
    Rocm54,
    Rocm53,
    Rocm52,
    Rocm511,
    Rocm42,
    Rocm41,
    Rocm401,
    Xpu,
};

std::string_view torch_backend_to_string(TorchBackend backend) noexcept;
std::optional<TorchBackend> parse_torch_backend(std::string_view s) noexcept;

/// Вернуть URL индекса PyTorch для указанного бэкенда.
const yv::dist::IndexUrl& torch_backend_index_url(TorchBackend backend);
/// Извлечь TorchBackend из URL индекса (`https://download.pytorch.org/whl/cu124` и т.п.).
std::optional<TorchBackend> torch_backend_from_index(const yv::dist::IndexUrl& index);
std::optional<TorchBackend> torch_backend_from_index(const yv::DisplaySafeUrl& index);
/// Версия CUDA, соответствующая бэкенду (если применимо).
std::optional<yv::Version> torch_backend_cuda_version(TorchBackend backend);
/// Версия ROCm, соответствующая бэкенду (если применимо).
std::optional<yv::Version> torch_backend_rocm_version(TorchBackend backend);

// ============================================================
// TorchSource — таблица URL/источников PyTorch по бэкенду и платформе
// ============================================================

struct TorchSource {
    /// URL индекса для конкретного бэкенда.
    static const yv::dist::IndexUrl& index_url(TorchBackend backend);
    /// Подобрать URL индекса CUDA по major.minor (например, 12.4 -> cu124).
    static std::optional<yv::dist::IndexUrl> cuda_index_url(int major, int minor);
    /// Подобрать URL индекса ROCm по major.minor (например, 6.3 -> rocm6.3).
    static std::optional<yv::dist::IndexUrl> rocm_index_url(int major, int minor);
    /// Вернуть список URL индексов для стратегии (с учётом ОС и драйвера).
    static std::vector<yv::dist::IndexUrl> index_urls_for(const struct TorchStrategy& strategy);
};

// ============================================================
// TorchMode (backend.rs)
// ============================================================

enum class TorchMode : std::uint8_t {
    Auto,
    Cpu,
    Cu132,
    Cu130,
    Cu129,
    Cu128,
    Cu126,
    Cu125,
    Cu124,
    Cu123,
    Cu122,
    Cu121,
    Cu120,
    Cu118,
    Cu117,
    Cu116,
    Cu115,
    Cu114,
    Cu113,
    Cu112,
    Cu111,
    Cu110,
    Cu102,
    Cu101,
    Cu100,
    Cu92,
    Cu91,
    Cu90,
    Cu80,
    Rocm72,
    Rocm71,
    Rocm70,
    Rocm64,
    Rocm63,
    Rocm624,
    Rocm62,
    Rocm61,
    Rocm60,
    Rocm57,
    Rocm56,
    Rocm55,
    Rocm542,
    Rocm54,
    Rocm53,
    Rocm52,
    Rocm511,
    Rocm42,
    Rocm41,
    Rocm401,
    Xpu,
};

std::string_view torch_mode_to_string(TorchMode mode) noexcept;
std::optional<TorchMode> parse_torch_mode(std::string_view s) noexcept;
std::optional<TorchBackend> torch_mode_to_backend(TorchMode mode) noexcept;

// ============================================================
// TorchStrategy (backend.rs)
// ============================================================

struct TorchStrategy {
    enum class Kind : std::uint8_t {
        Cuda,
        Amd,
        Xpu,
        Backend,
    };

    Kind kind{Kind::Backend};
    yv::tags::Os os{yv::tags::Os::current()};
    yv::Version driver_version;
    AmdGpuArchitecture gpu_architecture{AmdGpuArchitecture::Gfx900};
    TorchBackend backend{TorchBackend::Cpu};

    /// Построить стратегию по режиму, ОС и опциональным переопределениям.
    static TorchStrategy from_mode(
        TorchMode mode,
        const yv::tags::Os& os,
        const std::optional<yv::Version>& cuda_driver_version = std::nullopt,
        const std::optional<AmdGpuArchitecture>& amd_gpu_architecture = std::nullopt);

    /// Удобная перегрузка с текущей ОС.
    static TorchStrategy from_mode(TorchMode mode);

    /// Применима ли стратегия к данному пакету.
    [[nodiscard]] bool applies_to(const yv::PackageName& package_name) const;
    /// Имеет ли пакет системную зависимость (CUDA/ROCm).
    [[nodiscard]] bool has_system_dependency(const yv::PackageName& package_name) const;
    /// Список подходящих индексов PyTorch.
    [[nodiscard]] std::vector<yv::dist::IndexUrl> index_urls() const;

    bool operator==(const TorchStrategy&) const = default;
};

// ============================================================
// Обратная совместимость со старым API yv/torch.hpp
// ============================================================

/// Определить версию CUDA-драйвера / toolkit (безопасно, без запуска оболочки).
std::optional<std::string> detect_cuda_version();

/// Вернуть URL индекса PyTorch (через безопасное определение CUDA).
std::optional<std::string> torch_index_url();

} // namespace yv::torch
