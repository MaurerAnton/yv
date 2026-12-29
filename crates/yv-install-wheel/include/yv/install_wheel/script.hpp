#pragma once

// yv-install-wheel: генерация скриптов запуска (console_scripts / gui_scripts)
// Паритет с uv-install-wheel/src/script.rs и wheel.rs
// Пространство имён: yv::install

#include <compare>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::install {

namespace fs = std::filesystem;

// ============================================================================
// Ссылка на точку входа (аналог Script в uv-install-wheel/src/script.rs)
// ============================================================================

struct ScriptEntry {
    std::string name;
    std::string module;
    std::string function;

    /// Первый компонент составного имени функции (`mod_bar.sub_foo.func_baz` -> `mod_bar`).
    std::string import_name() const;

    /// Разобрать значение точки входа вида `foo.bar:main` или `foomod:main_bar [bar,baz]`.
    /// Дополнительные группы (extras) допускаются и игнорируются по PEP 621 / Entry Points.
    static std::optional<ScriptEntry> from_value(std::string_view script_name, std::string_view value);

    bool operator==(const ScriptEntry& other) const = default;
    std::strong_ordering operator<=>(const ScriptEntry& other) const = default;
};

// ============================================================================
// Точки входа (console_scripts / gui_scripts) из entry_points.txt
// ============================================================================

struct EntryPoints {
    std::vector<ScriptEntry> console_scripts;
    std::vector<ScriptEntry> gui_scripts;

    bool empty() const noexcept { return console_scripts.empty() && gui_scripts.empty(); }

    /// Итерация в порядке установки: сначала console_scripts (false), затем gui_scripts (true).
    std::vector<std::pair<ScriptEntry, bool>> iter_all() const;

    /// Разбор содержимого entry_points.txt (регистрозависимый INI, только разделитель `=`).
    /// Применяет специальную эвристику для `pip3` / `pip3.<python_minor>`.
    static std::variant<EntryPoints, std::string> parse(std::string_view ini, uint8_t python_minor = 0);

    /// Прочитать entry_points.txt из файла (отсутствие файла даёт пустой набор).
    static std::variant<EntryPoints, std::string> read(const fs::path& path, uint8_t python_minor = 0);
};

// ============================================================================
// Форматирование shebang и содержимого launcher-скриптов
// ============================================================================

inline constexpr std::string_view kShellShebang = "#!/bin/sh\n";

/// Сформировать строку shebang для интерпретатора Python.
/// Если длина > 127 байт, путь содержит пробел или включён relocatable-режим,
/// используется POSIX-обёртка `/bin/sh` с `'''exec' ... "$0" "$@" \n' '''`.
std::string format_shebang(const fs::path& executable,
                           std::string_view os_name,
                           bool relocatable = false);

/// Сформировать составной shell-shebang (для длинных путей / пробелов / relocatable).
std::string format_shell_shebang(const fs::path& executable, bool relocatable = false);

/// Выбрать путь к исполняемому файлу Python (с учётом GUI-лаунчера на Windows).
fs::path get_script_executable(const fs::path& sys_executable, bool is_gui);

/// Сформировать полный текст Python-скрипта точки входа с заданным shebang.
std::string get_script_launcher(const ScriptEntry& entry_point, std::string_view shebang);

/// Записать один launcher-скрипт в `bin_dir / entry.name`:
/// на POSIX — текстовый файл с правами 0755, на Windows — trampoline-лаунчер.
void write_script_launcher(const fs::path& bin_dir,
                           const ScriptEntry& entry,
                           const fs::path& python_executable,
                           std::string_view os_name,
                           bool is_gui = false,
                           bool relocatable = false);

/// Удалить установленный launcher-скрипт (включая `.exe`/`.exe.manifest` на Windows).
bool remove_script_launcher(const fs::path& bin_dir,
                            std::string_view script_name,
                            std::string_view os_name = "posix");

/// Проверить, является ли имя скрипта зарезервированным именем launcher'а (pv, python, python3 и др.).
bool reserved_script_name(std::string_view name);

} // namespace yv::install
