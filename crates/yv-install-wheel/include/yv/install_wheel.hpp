#pragma once

// yv-install-wheel: установка wheel-архивов (распаковка, связывание, скрипты, удаление)
// C++20 порт uv-install-wheel 0.14.0 (зонтичный заголовок + обратная совместимость)
// Пространство имён: yv::install

#include "yv/distribution_types.hpp"
#include "yv/install_wheel/linker.hpp"
#include "yv/install_wheel/record.hpp"
#include "yv/install_wheel/script.hpp"
#include "yv/install_wheel/uninstall.hpp"
#include "yv/install_wheel/wheel.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::install {

// ============================================================================
// Обратная совместимость: WheelName, WheelScript, WheelInstaller, Linker
// ============================================================================

/// Имя wheel-файла, разобранное на компоненты PEP 427.
struct WheelName {
    std::string distribution;  // имя пакета
    std::string version;       // версия PEP 440
    std::string build_tag;     // опциональный build tag
    std::string python_tag;    // например "py3", "cp310"
    std::string abi_tag;       // например "none", "abi3"
    std::string platform_tag;  // например "any", "manylinux_x86_64"

    static std::optional<WheelName> parse(std::string_view filename);
    std::string to_string() const;
};

/// Описание скрипта точки входа дистрибутива (совместимый фасад над ScriptEntry).
struct WheelScript {
    std::string name;       // имя команды
    std::string module;     // Python-модуль
    std::string function;   // функция в модуле
    std::string gui_script; // опциональный GUI-вариант

    /// Установить launcher-скрипт в `bin_dir` (POSIX 0755 / Windows trampoline).
    void install(const std::string& bin_dir) const;
    /// Удалить установленный launcher-скрипт из `bin_dir`.
    void uninstall(const std::string& bin_dir) const;
};

/// Установщик wheel — единый фасад для распаковки, связывания и генерации скриптов.
class WheelInstaller {
public:
    WheelInstaller() = default;

    /// Установить wheel-файл в `target_dir` (venv-префикс или site-packages).
    /// Без использования `std::system()`: байткод компилируется через безопасный
    /// `yv::unix_util::run_subprocess`.
    bool install(const std::string& wheel_path,
                 const std::string& target_dir,
                 bool generate_scripts = true,
                 bool compile_pyc = true);

    /// Удалить ранее установленный дистрибутив `dist_name` из `target_dir`.
    bool uninstall(const std::string& dist_name, const std::string& target_dir);

    /// Вернуть список установленных файлов дистрибутива `dist_name` в `target_dir`.
    std::vector<std::string> get_installed_files(const std::string& dist_name,
                                                 const std::string& target_dir) const;

private:
    bool unpack_wheel_legacy(const std::string& wheel_path, const std::string& target_dir);
    bool install_data_legacy(const std::string& src_dir, const std::string& target_dir);
    bool generate_wheel_scripts_legacy(const std::string& target_dir, const std::string& bin_dir);
    bool compile_python_files_legacy(const std::string& target_dir);

    std::string last_dist_name_;
    std::string last_dist_version_;
};

/// Совместимый класс Linker (фасад над `LinkMode` и `hardlinks_supported`).
class Linker {
public:
    using Mode = LinkMode;

    Linker() = default;

    /// Установить режим связывания.
    void set_mode(Mode mode) { mode_ = mode; }
    Mode mode() const { return mode_; }

    /// Связать файл или каталог из `src` в `dst`.
    bool link(const fs::path& src, const fs::path& dst);

    /// Проверить поддержку жёстких ссылок в каталоге `test_dir`.
    static bool hardlinks_supported(const fs::path& test_dir) {
        return yv::install::hardlinks_supported(test_dir);
    }

private:
    Mode mode_{Mode::Symlink};
    bool clone(const fs::path& src, const fs::path& dst);
    bool copy_dir(const fs::path& src, const fs::path& dst);
    bool hardlink_file(const fs::path& src, const fs::path& dst);
    bool symlink_file(const fs::path& src, const fs::path& dst);
};

} // namespace yv::install
