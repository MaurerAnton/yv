#pragma once

// yv-virtualenv: порт uv-virtualenv 0.14.0 (C++20)
// Создание PEP 405 виртуальных окружений без вызова внешних генераторов venv.
//
// Ссылки:
// - https://peps.python.org/pep-0405/
// - https://docs.python.org/3/library/venv.html

#include "yv/errors.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace yv::virtualenv {

// ============================================================
// Обнаружение платформы (совместимость и хелперы)
// ============================================================

enum class Platform { Linux, MacOS, Windows, Unknown };

Platform detect_platform() noexcept;
const char* platform_bin_dir(Platform p) noexcept;
const char* platform_lib_dir(Platform p) noexcept;
const char* platform_python_exe(Platform p) noexcept;

/// Расширение исполняемых файлов на платформе ("" на Unix, ".exe" на Windows).
std::string_view exe_suffix(Platform p) noexcept;

// ============================================================
// Подсказки, ошибки и режимы (паритет с uv-virtualenv/src/lib.rs)
// ============================================================

/// Тип ошибки создания виртуального окружения.
enum class ErrorKind {
    Io,
    NotFound,
    Python,
    Exists,
    ClearNonVirtualenv,
    NonUtf8Path,
};

/// Исключение создания виртуального окружения с подсказками (аналог uv_virtualenv::Error).
class VirtualenvError : public std::runtime_error {
public:
    ErrorKind kind{ErrorKind::Io};
    std::string name;
    std::filesystem::path path;
    yv::Hints hints;

    VirtualenvError(ErrorKind k, std::string message, std::string name_ = {},
                    std::filesystem::path path_ = {}, yv::Hints hints_ = yv::Hints::none())
        : std::runtime_error(std::move(message))
        , kind(k)
        , name(std::move(name_))
        , path(std::move(path_))
        , hints(std::move(hints_)) {}

    static VirtualenvError io(std::string message);
    static VirtualenvError not_found(std::string interpreter);
    static VirtualenvError python(std::string message);
    static VirtualenvError exists(std::string_view name, const std::filesystem::path& path);
    static VirtualenvError clear_non_virtualenv(const std::filesystem::path& path);
    static VirtualenvError non_utf8_path(const std::filesystem::path& path);
};

/// Значение prompt для оболочки внутри виртуального окружения (аналог Prompt).
struct Prompt {
    enum class Kind {
        CurrentDirectoryName,
        StaticText,
        None,
    };

    Kind kind{Kind::None};
    std::string value;

    static Prompt current_directory_name() { return Prompt{Kind::CurrentDirectoryName, {}}; }
    static Prompt static_text(std::string s) { return Prompt{Kind::StaticText, std::move(s)}; }
    static Prompt none() { return Prompt{Kind::None, {}}; }

    /// Разобрать аргумент CLI (".", строка или nullopt).
    static Prompt from_args(const std::optional<std::string>& prompt);

    /// Развернуть prompt в опциональную строку (с учётом CWD для CurrentDirectoryName).
    std::optional<std::string> resolve() const;

    bool operator==(const Prompt& other) const = default;
};

/// Разрешение очистки не-виртуального окружения (аналог ClearNonVirtualenv).
enum class ClearNonVirtualenv : uint8_t {
    Allow,
    Error,
};

/// Причина удаления существующего окружения (аналог RemovalReason).
struct RemovalReason {
    enum class Kind : uint8_t {
        UserRequest,
        TemporaryEnvironment,
        ManagedEnvironment,
    };

    Kind kind{Kind::UserRequest};
    ClearNonVirtualenv clear_non_virtualenv{ClearNonVirtualenv::Error};

    static RemovalReason user_request(ClearNonVirtualenv policy = ClearNonVirtualenv::Error) {
        return RemovalReason{Kind::UserRequest, policy};
    }
    static RemovalReason temporary_environment() {
        return RemovalReason{Kind::TemporaryEnvironment, ClearNonVirtualenv::Error};
    }
    static RemovalReason managed_environment() {
        return RemovalReason{Kind::ManagedEnvironment, ClearNonVirtualenv::Error};
    }

    std::string to_string() const;
    bool operator==(const RemovalReason& other) const = default;
};

/// Поведение при существующем каталоге (аналог OnExisting).
struct OnExisting {
    enum class Kind : uint8_t {
        Prompt,
        Fail,
        Allow,
        Remove,
    };

    Kind kind{Kind::Prompt};
    RemovalReason reason{RemovalReason::user_request()};

    static OnExisting prompt() { return OnExisting{Kind::Prompt, {}}; }
    static OnExisting fail() { return OnExisting{Kind::Fail, {}}; }
    static OnExisting allow() { return OnExisting{Kind::Allow, {}}; }
    static OnExisting remove(RemovalReason r = RemovalReason::user_request()) {
        return OnExisting{Kind::Remove, std::move(r)};
    }

    /// Вычислить OnExisting по флагам CLI (аналог OnExisting::from_args).
    static OnExisting from_args(bool allow_existing,
                                bool clear,
                                bool no_clear,
                                ClearNonVirtualenv clear_non_virtualenv = ClearNonVirtualenv::Error);

    bool operator==(const OnExisting& other) const = default;
};

/// Наполнение окружения pip/setuptools/wheel (аналог Seed).
enum class Seed : uint8_t {
    Disabled = 0,
    Enabled = 1,
};

inline Seed seed_from_args(bool seed) noexcept {
    return seed ? Seed::Enabled : Seed::Disabled;
}

// ============================================================
// Информация об интерпретаторе и вспомогательные хелперы
// ============================================================

struct PythonInfo {
    std::string executable;                 // /usr/bin/python3
    std::string base_executable;            // sys._base_executable
    std::string version;                    // 3.11.6
    std::string version_major;              // 3
    std::string version_minor;              // 11
    std::string prefix;                     // /usr
    std::string exec_prefix;                // /usr
    std::string base_prefix;                // /usr
    std::string base_exec_prefix;           // /usr
    std::string libdir;                     // /usr/lib/python3.11/site-packages
    std::string platlib;                    // lib/python3.11/site-packages
    std::string scripts_dir;                // bin (Unix) / Scripts (Windows)
    std::string site_packages;              // lib/python3.11/site-packages
    std::string implementation;             // cpython, pypy, graalpy
    std::string platform_python_implementation; // CPython, PyPy, GraalVM
    std::string os_name{"posix"};           // posix / nt
    std::string sys_platform;               // linux / darwin / win32
    int version_major_int{0};
    int version_minor_int{0};
    int pointer_size{8};                    // 4 или 8 байт
    bool gil_disabled{false};
    bool is_standalone{false};
    bool is_pypy() const noexcept { return implementation == "pypy"; }
    bool is_graalpy() const noexcept { return implementation == "graalpy"; }
    bool is_64bit() const noexcept { return pointer_size == 8; }
};

/// Обнаружить интерпретатор Python и его конфигурацию через yv::unix_util::run_subprocess.
/// Порядок поиска: явный путь, VIRTUAL_ENV, python3, python, поиск в PATH.
PythonInfo discover_python(std::string_view explicit_path = {});

// ============================================================
// PyVenvConfiguration (парсер и сериализатор pyvenv.cfg)
// ============================================================

/// Разобранная конфигурация pyvenv.cfg (паритет с PyVenvConfiguration).
struct PyVenvConfiguration {
    std::optional<std::string> home;
    std::optional<std::string> implementation;
    std::optional<std::string> uv;
    std::optional<std::string> yv;
    std::optional<std::string> version_info;
    std::optional<std::string> python_version;
    std::optional<bool> include_system_site_packages;
    std::optional<bool> relocatable;
    std::optional<bool> seed;
    std::optional<std::string> prompt;
    std::optional<std::string> base_prefix;
    std::optional<std::string> base_exec_prefix;
    std::optional<std::string> base_executable;
    std::optional<std::string> venvlauncher_command;

    /// Дополнительные нестандартные пары ключ=значение для сохранения при перезаписи.
    std::vector<std::pair<std::string, std::string>> extra;

    /// Разобрать содержимое pyvenv.cfg.
    static PyVenvConfiguration parse(std::string_view content);

    /// Прочитать pyvenv.cfg из каталога виртуального окружения.
    static std::optional<PyVenvConfiguration> from_dir(const std::filesystem::path& venv_dir);

    /// Сериализовать в текст pyvenv.cfg.
    std::string to_string() const;

    /// Записать pyvenv.cfg атомарно в указанный файл.
    void write_to(const std::filesystem::path& pyvenv_cfg_path) const;

    /// Получить значение по ключу pyvenv.cfg (включая extra).
    std::optional<std::string> get(std::string_view key) const;

    bool operator==(const PyVenvConfiguration& other) const = default;
};

// ============================================================
// VirtualEnvironment (паритет с uv_python_interpreter::VirtualEnvironment)
// ============================================================

/// Схема каталогов виртуального окружения.
struct VenvScheme {
    std::filesystem::path purelib;
    std::filesystem::path platlib;
    std::filesystem::path scripts;
    std::filesystem::path data;
    std::filesystem::path include;
};

/// Созданное виртуальное окружение.
class VirtualEnvironment {
public:
    VirtualEnvironment() = default;
    VirtualEnvironment(std::filesystem::path root,
                       std::filesystem::path executable,
                       std::filesystem::path base_executable,
                       VenvScheme scheme = {});

    /// Корневая директория виртуального окружения.
    const std::filesystem::path& root() const noexcept { return root_; }

    /// Директория исполняемых файлов (bin / Scripts).
    std::filesystem::path scripts() const;

    /// Директория site-packages (purelib).
    std::filesystem::path site_packages() const;

    /// Путь к platlib.
    std::filesystem::path platlib() const { return scheme_.platlib; }

    /// Путь к данным окружения.
    std::filesystem::path data() const { return scheme_.data; }

    /// Путь к заголовочным файлам окружения.
    std::filesystem::path include() const { return scheme_.include; }

    /// Полный путь к исполняемому файлу Python внутри окружения.
    const std::filesystem::path& python_executable() const noexcept { return executable_; }

    /// Путь к базовому исполняемому файлу Python.
    const std::filesystem::path& base_executable() const noexcept { return base_executable_; }

    /// Путь к файлу pyvenv.cfg.
    std::filesystem::path pyvenv_cfg() const;

    /// Схема каталогов.
    const VenvScheme& scheme() const noexcept { return scheme_; }

    /// Прочитать pyvenv.cfg окружения.
    std::optional<PyVenvConfiguration> read_pyvenv_cfg() const;

    /// Создать виртуальное окружение по расширенным опциям (точный паритет с virtualenv::create).
    static VirtualEnvironment create(const struct VenvCreateOptions& options);

private:
    std::filesystem::path root_;
    std::filesystem::path executable_;
    std::filesystem::path base_executable_;
    VenvScheme scheme_;
};

// ============================================================
// Расширенные опции создания виртуального окружения (паритет с uv-virtualenv)
// ============================================================

struct VenvCreateOptions {
    /// Целевой каталог виртуального окружения.
    std::filesystem::path location;

    /// Путь к интерпретатору Python (если пусто — discover_python()).
    std::filesystem::path python_executable;

    /// Предварительно обнаруженная информация об интерпретаторе (опционально).
    std::optional<PythonInfo> python_info;

    /// Prompt окружения.
    Prompt prompt{Prompt::none()};

    /// Включать системные site-packages.
    bool system_site_packages{false};

    /// Делать скрипты активации переносимыми (--relocatable).
    bool relocatable{false};

    /// Наполнять окружение pip/setuptools/wheel.
    Seed seed{Seed::Disabled};

    /// Разрешить существующее окружение (--allow-existing).
    bool allow_existing{false};

    /// Удалить существующее окружение (--clear).
    bool clear{false};

    /// Явная политика обработки существующего каталога (если задана, перекрывает allow_existing/clear).
    std::optional<OnExisting> on_existing;

    /// Политика для --clear при не-виртуальном каталоге.
    ClearNonVirtualenv clear_non_virtualenv{ClearNonVirtualenv::Error};

    /// Отсечение версий новее (переносится в pyvenv.cfg при необходимости).
    std::optional<std::string> exclude_newer;

    /// Не учитывать проектный pyvenv.cfg (флаг --no-project).
    bool no_project{false};

    /// Явные поля base-prefix / base-exec-prefix / base-executable для pyvenv.cfg.
    std::optional<std::string> base_prefix;
    std::optional<std::string> base_exec_prefix;
    std::optional<std::string> base_executable_override;

    /// Переопределение базового исполняемого файла Python.
    std::optional<std::filesystem::path> base_executable;

    /// Целевая платформа (по умолчанию определяется у хоста).
    std::optional<Platform> target_platform;
};

// ============================================================
// Удобные функции рендеринга и шаблонов
// ============================================================

/// Заменить плейсхолдеры вида `{{ NAME }}` в шаблоне (аналог render_template).
std::string render_template(std::string_view tmpl,
                            const std::vector<std::pair<std::string, std::string>>& replacements);

/// Нужен ли патч distutils (_virtualenv.py) — Python < 3.10 (аналог install_distutils_patch).
bool install_distutils_patch(int version_major, int version_minor) noexcept;

/// Относительный путь от каталога скриптов к purelib (с экранированием '\\' -> '\\\\').
std::string relative_site_packages_path(const std::filesystem::path& purelib,
                                        const std::filesystem::path& platlib,
                                        const std::filesystem::path& scripts,
                                        std::string_view path_sep);

/// Сформировать полный текст скрипта активации по имени файла.
std::string generate_activate_script_by_name(const std::string& script_name,
                                             const std::filesystem::path& location,
                                             const std::filesystem::path& purelib,
                                             const std::filesystem::path& platlib,
                                             const std::filesystem::path& scripts,
                                             const std::optional<std::string>& resolved_prompt,
                                             bool relocatable,
                                             Platform plt);

// ============================================================
// Обратная совместимость: VenvOptions и существующие функции
// ============================================================

struct VenvOptions {
    std::filesystem::path path;       // целевой каталог (по умолчанию .venv)
    std::string python;               // исполняемый файл Python
    bool with_pip{true};              // установить pip после создания
    bool with_setuptools{false};      // установить setuptools
    bool system_site_packages{false}; // доступ к системным site-packages
    bool clear{false};                // удалить существующий каталог перед созданием
    bool symlinks{true};              // использовать симлинки вместо копий
    bool upgrade_deps{false};         // обновить pip/setuptools
    std::string prompt;               // пользовательский prompt
    bool relocatable{false};          // переносимые скрипты активации
    bool allow_existing{false};       // разрешить существующее окружение
    bool fail_on_existing{false};     // падать при существующем каталоге
};

/// Создать виртуальное окружение по пути.
/// Возвращает true при успехе, false при ошибке (сообщение об ошибке выводится в stderr).
bool create(const std::filesystem::path& path,
            const std::string& python = "python3",
            bool seed = false,
            bool pip = true);

/// Создать виртуальное окружение с полными опциями (совместимый интерфейс).
/// Возвращает 0 при успехе, ненулевой код при ошибке.
int create_venv(const VenvOptions& opts);

/// Полная версия create_venv с исключением при ошибке (паритет с uv_virtualenv::create_venv).
VirtualEnvironment create_venv(const VenvCreateOptions& opts);

/// Проверить, является ли каталог валидным виртуальным окружением.
bool exists(const std::filesystem::path& path);

/// Получить путь к интерпретатору Python внутри окружения.
std::optional<std::string> python_path(const std::filesystem::path& venv);

/// Получить строку версии Python из окружения (читает pyvenv.cfg или проверяет симлинк).
std::optional<std::string> venv_version(const std::filesystem::path& venv);

// ============================================================
// Внутренние хелперы (экспонированы для тестирования)
// ============================================================

/// Сгенерировать содержимое pyvenv.cfg (совместимый вариант).
std::string generate_pyvenv_cfg(const PythonInfo& info,
                                const VenvOptions& opts);

/// Сгенерировать содержимое pyvenv.cfg (полный вариант).
PyVenvConfiguration build_pyvenv_cfg(const PythonInfo& info,
                                     const VenvCreateOptions& opts,
                                     const std::filesystem::path& python_home,
                                     bool using_minor_version_link);

/// Сгенерировать bash activate скрипт (совместимый вариант).
std::string generate_activate_script(const PythonInfo& info,
                                     const std::filesystem::path& venv_path,
                                     Platform plt);

/// Сгенерировать fish activate скрипт (совместимый вариант).
std::string generate_activate_fish(const PythonInfo& info,
                                   const std::filesystem::path& venv_path,
                                   Platform plt);

/// Сгенерировать csh activate скрипт (совместимый вариант).
std::string generate_activate_csh(const PythonInfo& info,
                                  const std::filesystem::path& venv_path,
                                  Platform plt);

/// Сгенерировать PowerShell activate скрипт (совместимый вариант).
std::string generate_activate_ps1(const PythonInfo& info,
                                  const std::filesystem::path& venv_path,
                                  Platform plt);

} // namespace yv::virtualenv
