#pragma once

// yv-install-wheel: связывание файлов распакованного wheel в site-packages
// Паритет с uv-install-wheel/src/linker.rs и archive.rs
// Пространство имён: yv::install

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "yv/distribution_filename.hpp"
#include "yv/fs.hpp"
#include "yv/pypi_types/direct_url.hpp"

namespace yv::install {

namespace fs = std::filesystem;

// ============================================================================
// Режим связывания (паритет с uv_fs::link::LinkMode / Linker::Mode)
// ============================================================================

enum class LinkMode {
    Clone,
    Copy,
    Hardlink,
    Symlink,
};

const char* link_mode_name(LinkMode mode) noexcept;
std::optional<LinkMode> link_mode_from_str(std::string_view s) noexcept;
yv::fs_util::LinkMode to_fs_link_mode(LinkMode mode) noexcept;
LinkMode from_fs_link_mode(yv::fs_util::LinkMode mode) noexcept;

// ============================================================================
// Layout: расположение целевого окружения Python
// ============================================================================

struct Layout {
    /// Исполняемый файл Python (`sys.executable`).
    fs::path sys_executable;
    /// Версия Python `(major, minor)`.
    std::pair<uint8_t, uint8_t> python_version{3, 12};
    /// Значение `os.name` (`"posix"` или `"nt"`).
    std::string os_name{"posix"};
    /// Пути схемы установки Python (`sysconfig.get_paths()`).
    yv::pypi::Scheme scheme;

    bool is_windows() const noexcept { return os_name == "nt"; }
};

// ============================================================================
// Locks: поблочные/пофайловые блокировки для параллельной установки
// ============================================================================

class Locks {
public:
    /// Захватить мьютекс для указанного относительного пути (или корня).
    std::unique_lock<std::mutex> lock_path(const fs::path& key);
    /// Статистика количества отслеживаемых ключей.
    size_t tracked_count() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_{std::make_shared<Impl>()};
};

// ============================================================================
// ArchiveFileMetadata: метаданные бинарных файлов извлечённого архива
// ============================================================================

struct ArchiveFileMetadata {
    std::vector<fs::path> executables;
    std::vector<fs::path> shared_libraries;

    static ArchiveFileMetadata from_files(const std::vector<std::pair<fs::path, bool>>& files);
    bool empty() const noexcept { return executables.empty() && shared_libraries.empty(); }
    std::vector<fs::path> binary_paths() const;

    /// Прочитать метаданные (простой текстовый формат `<tag>\t<path>`).
    static std::optional<ArchiveFileMetadata> read_from(const fs::path& path);
    /// Атомарно записать метаданные.
    void write_to(const fs::path& path) const;
};

// ============================================================================
// InstallState: разделяемое состояние установки колес
// ============================================================================

struct InstallState {
    Locks locks;
    bool hardlink_binaries{false};
    std::optional<fs::path> archive_metadata_dir;

    InstallState() = default;

    InstallState with_hardlink_binaries(bool enable) const {
        InstallState copy = *this;
        copy.hardlink_binaries = enable;
        return copy;
    }

    InstallState with_archive_metadata(fs::path dir) const {
        InstallState copy = *this;
        copy.archive_metadata_dir = std::move(dir);
        return copy;
    }
};

// ============================================================================
// Связывание дерева файлов извлечённого wheel в site-packages
// ============================================================================

/// Связать все файлы из распакованного wheel-каталога `wheel_dir` в `site_packages`.
/// Сохраняет `RECORD` независимой копией (не жёсткой ссылкой/симлинком),
/// поддерживает слияние существующих директорий (`Merge`).
/// Возвращает фактически использованный режим связывания.
LinkMode link_wheel_files(LinkMode link_mode,
                          const fs::path& site_packages,
                          const fs::path& wheel_dir,
                          const fs::path& dist_info_name,
                          const InstallState& state = {});

/// Проверить, поддерживаются ли жёсткие ссылки в каталоге `test_dir`.
bool hardlinks_supported(const fs::path& test_dir);

} // namespace yv::install
