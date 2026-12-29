#pragma once

// yv-build-backend: сборка wheel (PEP 427) и editable wheel (PEP 660)
// Порт uv-build-backend::wheel

#include "yv/build_backend/metadata.hpp"
#include "yv/build_backend/settings.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace yv::build_backend {

// ============================================================================
// WheelFileEntry
// ============================================================================

/// Запись о файле, подлежащем упаковке в wheel.
struct WheelFileEntry {
    /// Путь внутри wheel (всегда с прямыми слэшами `/`).
    std::string wheel_path;
    /// Путь к файлу на диске.
    std::filesystem::path source_path;
    /// Есть ли бит исполнения на файле (или это скрипт).
    bool executable{false};
    /// Размер файла на диске в байтах.
    std::uint64_t size_bytes{0};
};

// ============================================================================
// Обнаружение файлов wheel
// ============================================================================

/// Найти все файлы, которые должны попасть в wheel (без `.dist-info`).
/// Поддерживает как `src/<pkg>` (layout src), так и плоский `<pkg>`; namespace-пакеты;
/// фильтрацию через `yv-globfilter` (`source-include`/`source-exclude`/`wheel-exclude`)
/// и встроенные исключения (`__pycache__`, `*.pyc`, `.git`, ...).
std::vector<WheelFileEntry> list_wheel_files(const std::filesystem::path& source_tree,
                                             const BuildBackendSettings& settings = {});

/// Найти файлы, включаемые в wheel с уже разобранными метаданными (удобно при переиспользовании).
std::vector<WheelFileEntry> list_wheel_files(const std::filesystem::path& source_tree,
                                             const BuildBackendSettings& settings,
                                             const PyProjectMetadata& metadata);

/// Определить имя модуля по умолчанию (для `.pth` editable wheel и проверок).
std::string detect_module_name(const std::filesystem::path& source_tree,
                               const BuildBackendSettings& settings = {});

// ============================================================================
// Сборка wheel (PEP 427)
// ============================================================================

/// Собрать обычный `.whl` в каталог `wheel_directory`.
/// Если передан `metadata_directory` с готовым `.dist-info`, используется его содержимое.
/// Возвращает имя созданного `.whl` файла (например, `pkg-1.0.0-py3-none-any.whl`).
std::string build_wheel(const std::filesystem::path& source_tree,
                        const std::filesystem::path& wheel_directory,
                        const BuildBackendSettings& settings = {},
                        const std::filesystem::path& metadata_directory = {});

// ============================================================================
// Сборка editable wheel (PEP 660)
// ============================================================================

/// Собрать реальный editable `.whl` (PEP 660):
/// содержит `<pkg>.pth` с путём к `module_root` и `.dist-info/{METADATA,WHEEL,RECORD,entry_points.txt}`.
/// Возвращает имя созданного `.whl` файла.
std::string build_editable(const std::filesystem::path& source_tree,
                           const std::filesystem::path& wheel_directory,
                           const BuildBackendSettings& settings = {});

// ============================================================================
// Подготовка метаданных (PEP 517 prepare_metadata_for_build_wheel / editable)
// ============================================================================

/// Создать каталог `<metadata_directory>/<name>-<version>.dist-info` с файлами
/// `METADATA`, `WHEEL`, `entry_points.txt` (при наличии) и лицензиями.
/// Возвращает имя созданного `.dist-info` каталога.
std::string prepare_metadata_for_build_wheel(const std::filesystem::path& source_tree,
                                             const std::filesystem::path& metadata_directory,
                                             const BuildBackendSettings& settings = {});

/// То же для editable wheel (PEP 660 `prepare_metadata_for_build_editable`).
std::string prepare_metadata_for_build_editable(const std::filesystem::path& source_tree,
                                                const std::filesystem::path& metadata_directory,
                                                const BuildBackendSettings& settings = {});

} // namespace yv::build_backend
