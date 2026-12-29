#pragma once

// yv-install-wheel: удаление установленных дистрибутивов (wheel, egg, legacy editable)
// Паритет с uv-install-wheel/src/uninstall.rs
// Пространство имён: yv::install

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace yv::install {

namespace fs = std::filesystem;

// ============================================================================
// Статистика удаления
// ============================================================================

struct UninstallStats {
    size_t file_count{0};
    size_t dir_count{0};
};

// ============================================================================
// Безопасная проверка путей RECORD (защита от выхода за пределы site-packages)
// ============================================================================

/// Проверить, что путь `rel` из RECORD не выходит за пределы `base_dir`
/// (не содержит `..`, не является абсолютным путём вне `base_dir`).
bool is_safe_record_path(std::string_view rel);

/// Разрешить путь записи RECORD относительно `base_dir` с проверкой безопасности.
/// Возвращает nullopt, если путь небезопасен или выходит за пределы `base_dir`.
std::optional<fs::path> resolve_record_path(const fs::path& base_dir,
                                            std::string_view record_path);

// ============================================================================
// Удаление wheel-дистрибутива по `.dist-info`
// ============================================================================

/// Удалить установленный wheel по пути к его каталогу `.dist-info`:
/// - читает `RECORD` и отклоняет пути, выходящие за пределы префикса/site-packages;
/// - удаляет установленные файлы, скрипты и сопутствующие `.pyc` / `__pycache__`;
/// - подчищает пустые родительские каталоги;
/// - удаляет сам каталог `.dist-info`.
/// Бросает `std::runtime_error` при небезопасном пути в `RECORD` или I/O ошибке.
UninstallStats uninstall_wheel(const fs::path& dist_info_dir,
                               std::string_view os_name = "posix");

// ============================================================================
// Удаление egg-дистрибутива (`.egg-info` / `.egg`)
// ============================================================================

/// Удалить egg-дистрибутив по пути к файлу или каталогу `.egg-info` / `.egg`.
/// Бросает `std::runtime_error`, если путь не существует или не является egg-каталогом/файлом.
UninstallStats uninstall_egg(const fs::path& egg_path);

// ============================================================================
// Удаление legacy editable (`.pth`-файл)
// ============================================================================

/// Удалить legacy editable-установку по пути к `.pth`-файлу и опционально каталогу.
UninstallStats uninstall_legacy_editable(const fs::path& pth_file,
                                         std::optional<fs::path> editable_dir = std::nullopt);

} // namespace yv::install
