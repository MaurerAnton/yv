#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::shell {

/// Поддерживаемые оболочки (паритет с uv-shell Shell + дополнительные варианты).
enum class Shell {
    /// Bourne Again SHell (bash)
    Bash,
    /// Friendly Interactive SHell (fish)
    Fish,
    /// PowerShell
    Powershell,
    /// Алиас для PowerShell
    PowerShell = Powershell,
    /// Cmd (Command Prompt)
    Cmd,
    /// Z SHell (zsh)
    Zsh,
    /// Nushell
    Nushell,
    /// C SHell (csh)
    Csh,
    /// Korn SHell (ksh)
    Ksh,
    /// Elvish
    Elvish,
    /// POSIX sh
    Sh,
};

/// Изменение окружения оболочки.
struct EnvModification {
    enum class Kind {
        PrependPath,
        AppendPath,
        SetEnv,
    };

    Kind kind{Kind::PrependPath};
    std::filesystem::path path;
    std::string name;
    std::string value;

    static EnvModification prepend_path(const std::filesystem::path& p) {
        EnvModification m;
        m.kind = Kind::PrependPath;
        m.path = p;
        return m;
    }

    static EnvModification append_path(const std::filesystem::path& p) {
        EnvModification m;
        m.kind = Kind::AppendPath;
        m.path = p;
        return m;
    }

    static EnvModification set_env(std::string n, std::string v) {
        EnvModification m;
        m.kind = Kind::SetEnv;
        m.name = std::move(n);
        m.value = std::move(v);
        return m;
    }

    /// Сгенерировать shell-команду для данного изменения.
    std::string to_command(Shell shell) const;
};

/// Результат обновления конфигурационного файла оболочки.
enum class ConfigurationUpdate {
    Created,
    Updated,
    Unchanged,
};

/// Методы расширения enum Shell.
struct ShellMethods {
    static std::string to_string(Shell s);
    static std::optional<Shell> from_str(std::string_view s);
    static std::optional<Shell> from_shell_path(const std::filesystem::path& path);
    static std::optional<Shell> from_env();
    static std::optional<Shell> from_clap_env();
    static bool supports_update(Shell s);
    static std::vector<std::filesystem::path> configuration_files(Shell s);
    static bool contains_path(const std::filesystem::path& path);
    static std::optional<std::string> prepend_path(Shell s, const std::filesystem::path& path);
    static std::optional<std::string> append_path(Shell s, const std::filesystem::path& path);
    static std::string quote(Shell s, const std::filesystem::path& path);
    static std::string modify(Shell s, const EnvModification& mod);
    static std::string activate_command(Shell s, const std::filesystem::path& venv_path);
};

// Удобные свободные функции
std::string shell_name(Shell s);
std::string quote_for_shell(Shell s, const std::filesystem::path& path);
std::optional<Shell> parse_shell(std::string_view s);

// ============================================================
// Цитирование / экранирование (паритет с uv-shell/src/shlex.rs)
// ============================================================

/// Экранировать строку для использования внутри одинарных кавычек POSIX.
std::string escape_posix_for_single_quotes(std::string_view s);

/// Заключить путь в кавычки при необходимости для POSIX-совместимой оболочки.
std::string shlex_posix(std::string_view executable);

/// Заключить путь в кавычки при необходимости для PowerShell / cmd.
std::string shlex_windows(std::string_view executable, Shell shell);

/// Обновить конфигурационный файл оболочки, добавив команду, если её ещё нет.
ConfigurationUpdate update_configuration_file(const std::filesystem::path& path, std::string_view command);

// ============================================================
// WindowsRunnable (паритет с uv-shell/src/runnable.rs)
// ============================================================

struct WindowsRunnable {
    /// Сформировать argv для запуска скрипта Windows (.exe/.ps1/.cmd/.bat) из каталога скриптов.
    static std::vector<std::string> from_script_path(const std::filesystem::path& script_path,
                                                     std::string_view runnable_name);
};

// ============================================================
// Совместимость со старыми функциями yv::shell
// ============================================================

/// Определить текущую оболочку (возвращает имя в нижнем регистре, по умолчанию "bash").
std::string detect();

/// Команда активации виртуального окружения для указанной оболочки.
std::string activate_cmd(const std::string& venv_path, const std::string& shell_name);

} // namespace yv::shell
