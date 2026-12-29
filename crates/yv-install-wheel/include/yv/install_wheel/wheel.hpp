#pragma once

// yv-install-wheel: распаковка, валидация и сквозная установка wheel-архивов
// Паритет с uv-install-wheel/src/wheel.rs и install.rs
// Пространство имён: yv::install

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "yv/install_wheel/linker.hpp"
#include "yv/install_wheel/record.hpp"
#include "yv/install_wheel/script.hpp"
#include "yv/pypi_types/direct_url.hpp"

namespace yv::install {

namespace fs = std::filesystem;

// ============================================================================
// DistInfoName
// ============================================================================

struct DistInfoName {
    fs::path path; // например `pkg-1.0.dist-info`

    std::string as_str() const { return path.filename().string(); }
    const fs::path& as_path() const noexcept { return path; }

    /// Имя соответствующего каталога `.data`: `<dist>-<ver>.data`.
    fs::path data_dir_name() const;

    bool operator==(const DistInfoName& other) const { return path == other.path; }
};

// ============================================================================
// Метаданные WHEEL и METADATA
// ============================================================================

enum class LibKind {
    Pure,
    Plat,
};

struct WheelMetadata {
    std::optional<std::string> wheel_version;
    int major_version{0};
    int minor_version{0};
    std::optional<std::string> generator;
    bool root_is_purelib{true};
    std::vector<std::string> tags;

    LibKind lib_kind() const noexcept {
        return root_is_purelib ? LibKind::Pure : LibKind::Plat;
    }

    /// Разобрать и проверить содержимое файла `WHEEL`.
    /// Паритет с `WheelFile::parse`: требует Wheel-Version с major == 1.
    static std::variant<WheelMetadata, std::string> parse(std::string_view content);
};

/// Результат чтения `.dist-info` из wheel-архива без распаковки на диск.
struct WheelDistInfoInfo {
    std::string dist_info_dir; // например `pkg-1.0.dist-info`
    std::optional<std::string> metadata;
    std::optional<std::string> wheel;
    std::optional<std::string> record;
    std::optional<std::string> entry_points;
};

// ============================================================================
// Поиск `.dist-info` и чтение метаданных
// ============================================================================

/// Найти единственный каталог `*.dist-info` в `wheel_dir`.
/// Паритет с `find_dist_info`: ошибка, если каталогов нет или их несколько.
std::variant<DistInfoName, std::string> find_dist_info(const fs::path& wheel_dir);

/// Прочитать содержимое `METADATA`, `WHEEL`, `RECORD`, `entry_points.txt` из zip-архива wheel.
std::variant<WheelDistInfoInfo, std::string> read_dist_info_from_wheel(const fs::path& wheel_path);

// ============================================================================
// Распаковка wheel
// ============================================================================

/// Распаковать `.whl` в `target_dir` через нативный `yv::extract::extract_zip`
/// (с проверкой безопасности путей Zip-Slip и сохранением прав исполнения).
/// При `validate == true` проверяет наличие единственного `.dist-info`, `WHEEL` и `METADATA`.
void unpack_wheel(const fs::path& wheel_path,
                  const fs::path& target_dir,
                  bool validate = true);

// ============================================================================
// Сквозная установка wheel
// ============================================================================

/// Режим записи метаданных установщика (паритет с `InstallerMetadata`).
enum class InstallerMetadata {
    Disabled,
    Direct,
    Transitive,
};

struct InstallOptions {
    /// Распаковывать wheel во временный каталог, связывать и удалять временный каталог.
    /// Если false — `wheel_dir` уже содержит распакованный wheel.
    bool from_zip{false};
    /// Делать пути в shebang переносимыми (всегда через `/bin/sh`).
    bool relocatable{false};
    /// Режим связывания файлов в `site-packages`.
    LinkMode link_mode{LinkMode::Copy};
    /// Метаданные установщика (`INSTALLER`, `REQUESTED`, `direct_url.json`).
    InstallerMetadata installer_metadata{InstallerMetadata::Direct};
    /// Имя установщика (по умолчанию `"yv"`).
    std::string installer{"yv"};
    /// Необязательный PEP 610 `direct_url.json`.
    std::optional<yv::pypi::DirectUrl> direct_url;
    /// Компилировать `.py` в `.pyc` через `sys_executable -m compileall`.
    bool compile_bytecode{false};
    /// Генерировать launcher-скрипты из `entry_points.txt`.
    bool generate_scripts{true};
    /// Проверять имя и версию METADATA против имени файла wheel.
    bool check_wheel_filename{false};
    /// Переопределить имя дистрибутива/версии для проверки (если check_wheel_filename == true).
    std::optional<std::string> expected_distribution;
    std::optional<std::string> expected_version;
};

/// Полный цикл установки wheel:
/// распаковка (при `opts.from_zip`) → валидация → связывание (`link_wheel_files`) →
/// генерация скриптов из `entry_points.txt` → перенос `.data/{purelib,platlib,headers,scripts,data}` →
/// запись `INSTALLER` / `REQUESTED` / `direct_url.json` / `RECORD` →
/// опциональная компиляция байткода через `yv::unix_util::run_subprocess`.
void install_wheel(const Layout& layout,
                   const fs::path& wheel_path,
                   InstallOptions opts = {});

/// Версия для уже распакованного в `unpacked_dir` wheel.
void install_unpacked_wheel(const Layout& layout,
                            const fs::path& unpacked_dir,
                            InstallOptions opts = {});

} // namespace yv::install
