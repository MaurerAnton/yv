#pragma once

// yv-python-interpreter: описание и интроспекция интерпретатора Python
// Паритет с upstream crates/uv-python-interpreter (interpreter.rs, virtualenv.rs)
// Пространство имён: yv::python

#include "yv/fs.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/platform.hpp"
#include "yv/pypi_types.hpp"
#include "yv/python_types.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::python {

// ============================================================================
// Схема каталогов интерпретатора (stdlib/platlib/purelib/scripts/data/include)
// ============================================================================

struct InterpreterScheme {
    std::filesystem::path purelib;
    std::filesystem::path platlib;
    std::filesystem::path scripts;
    std::filesystem::path data;
    std::filesystem::path include;

    bool operator==(const InterpreterScheme& other) const = default;
};

// ============================================================================
// Ошибки интроспекции интерпретатора
// ============================================================================

enum class InterpreterErrorKind : uint8_t {
    NotFound,
    BrokenLink,
    QueryFailed,
    InvalidResponse,
    UnsupportedVersion,
    Io,
};

struct InterpreterError : public std::runtime_error {
    InterpreterErrorKind kind{InterpreterErrorKind::QueryFailed};
    std::filesystem::path executable;
    std::string detail;

    InterpreterError(InterpreterErrorKind k, std::string msg,
                     std::filesystem::path exe = {}, std::string det = {})
        : std::runtime_error(std::move(msg))
        , kind(k)
        , executable(std::move(exe))
        , detail(std::move(det)) {}

    static InterpreterError not_found(std::string msg, std::filesystem::path exe = {}) {
        return InterpreterError(InterpreterErrorKind::NotFound, std::move(msg), std::move(exe));
    }
    static InterpreterError query_failed(const std::filesystem::path& exe, std::string msg) {
        return InterpreterError(InterpreterErrorKind::QueryFailed, std::move(msg), exe);
    }
    static InterpreterError invalid_response(const std::filesystem::path& exe, std::string msg) {
        return InterpreterError(InterpreterErrorKind::InvalidResponse, std::move(msg), exe);
    }
};

// ============================================================================
// Вспомогательные функции путей и поиска исполняемых файлов
// ============================================================================

/// Канонизировать путь к исполняемому файлу (раскрытие симлинков с fallback).
std::filesystem::path canonicalize_executable(const std::filesystem::path& path);

/// Имя исполняемого файла Python на текущей платформе ("python.exe" / "python").
std::string default_python_executable_name();

/// Найти исполняемый файл по имени в каталоге (учитывает расширения на Windows).
std::optional<std::filesystem::path> find_executable_in_dir(
    const std::filesystem::path& dir,
    std::string_view name);

/// Найти исполняемый файл по имени в переменной PATH.
std::optional<std::filesystem::path> find_executable_in_path(std::string_view name);

/// Проверить, является ли каталог виртуальным окружением (наличие pyvenv.cfg).
bool is_virtualenv_dir(const std::filesystem::path& dir);

/// Найти путь к каталогу site-packages внутри виртуального окружения.
std::optional<std::filesystem::path> find_venv_site_packages(
    const std::filesystem::path& venv_dir,
    const PythonVersion& version);

/// Определить корень виртуального окружения по пути к исполняемому файлу.
std::optional<std::filesystem::path> find_virtualenv_root(const std::filesystem::path& executable);

/// Проверить, является ли каталог валидным виртуальным окружением (pyvenv.cfg + python).
bool is_valid_virtualenv_root(const std::filesystem::path& root);

/// Прочитать версию Python из pyvenv.cfg виртуального окружения.
std::optional<PythonVersion> virtualenv_version_from_cfg(const std::filesystem::path& root);

// ============================================================================
// Interpreter — обнаруженный и проверенный интерпретатор Python
// ============================================================================

struct Interpreter {
    /// Источник обнаружения (Managed, SearchPath, Venv, Conda и т.д.).
    PythonSource source{PythonSource::ProvidedPath};

    /// Схема каталогов (purelib/platlib/scripts/data/include).
    InterpreterScheme scheme;

    /// Проверенный путь к исполняемому файлу.
    std::filesystem::path sys_executable;

    /// Системный/виртуальный префикс (sys.prefix).
    std::filesystem::path sys_prefix;

    /// Префикс базового интерпретатора (sys.base_prefix).
    std::filesystem::path sys_base_prefix;

    /// Каталог стандартной библиотеки.
    std::filesystem::path stdlib;

    /// Путь к purelib, platlib, scripts, data, include (дублируют схему для удобства).
    std::filesystem::path platlib;
    std::filesystem::path purelib;
    std::filesystem::path scripts;
    std::filesystem::path data;
    std::filesystem::path include;

    /// Поля для PEP 508 маркеров.
    std::string os_name;
    std::string sys_platform;
    std::string platform_machine;
    std::string platform_system;
    std::string platform_release;
    std::string platform_version;
    std::string python_full_version;
    std::string python_version;
    std::string implementation_name;
    std::string implementation_version;
    std::string platform_python_implementation;

    /// Целочисленные компоненты версии.
    uint8_t python_major{0};
    uint8_t python_minor{0};
    uint8_t python_patch{0};
    std::optional<yv::Prerelease> python_prerelease;

    /// ABI-тег (например "cp312", "pypy310_pp73", "graalpy_310_native").
    std::string abi_tag;

    /// Платформенный тег (например "linux_x86_64", "manylinux_2_17_x86_64").
    std::string platform_tag;

    /// Указывает ли sys.abiflags на free-threaded сборку ("t" в abiflags).
    bool gil_disabled{false};

    /// Признак отладочной сборки ("d" в abiflags).
    bool debug_enabled{false};

    /// Размер указателя в байтах (4 или 8).
    uint8_t pointer_size{8};

    /// Путь к файлу метаданных EXTERNALLY-MANAGED (если существует).
    std::optional<std::filesystem::path> externally_managed;

    /// Версия Python как объект PythonVersion.
    PythonVersion version() const {
        return PythonVersion::from_components(
            python_major, python_minor, python_patch, python_prerelease);
    }

    /// Пара (major, minor).
    std::pair<uint8_t, uint8_t> major_minor() const noexcept {
        return {python_major, python_minor};
    }

    /// Версия реализации (major.minor.patch) в виде PEP 440 Version.
    yv::Version implementation_version_pep440() const;

    /// Полный путь к исполняемому файлу (синоним sys_executable).
    const std::filesystem::path& executable() const noexcept { return sys_executable; }

    /// Путь к каталогу site-packages (purelib).
    const std::filesystem::path& site_packages() const noexcept { return purelib; }

    /// Проверить, является ли интерпретатор виртуальным окружением.
    bool is_virtualenv() const;

    /// Проверить, является ли интерпретатор управляемой установкой yv.
    bool is_managed() const noexcept { return source == PythonSource::Managed; }

    /// Построить PEP 508 MarkerEnvironment для маркеров зависимостей.
    MarkerEnvironment markers() const;

    /// Построить ResolverMarkerEnvironment для резолвера и кэша.
    yv::pypi::ResolverMarkerEnvironment resolver_markers() const;

    /// Найти конкретный интерпретатор по пути (с интроспекцией через subprocess).
    /// Паритет с `Interpreter::query`.
    static std::variant<Interpreter, InterpreterError> query(
        const std::filesystem::path& executable,
        PythonSource source = PythonSource::ProvidedPath);

    /// Найти интерпретатор по имени/пути (поиск в файловой системе и PATH).
    static std::optional<Interpreter> find_interpreter(
        std::string_view query,
        PythonSource source = PythonSource::ProvidedPath);

    /// Найти Python по умолчанию в системе (VIRTUAL_ENV -> PATH -> системные пути).
    static std::optional<Interpreter> find_default_python();

    /// Найти все интерпретаторы Python в стандартных местах и PATH (дедупликация по realpath).
    static std::vector<Interpreter> find_all_interpreters();

    /// Строковое представление (Display).
    std::string to_string() const;

    bool operator==(const Interpreter& other) const {
        return sys_executable == other.sys_executable &&
               python_major == other.python_major &&
               python_minor == other.python_minor &&
               python_patch == other.python_patch;
    }
};

// ============================================================================
// Вспомогательные парсеры вывода интроспекции
// ============================================================================

/// Построить Interpreter из JSON-ответа интроспекции Python-скрипта.
std::variant<Interpreter, InterpreterError> interpreter_from_json(
    const std::filesystem::path& executable,
    PythonSource source,
    std::string_view json_text);

/// Построить ResolverMarkerEnvironment из Interpreter.
yv::pypi::ResolverMarkerEnvironment resolver_marker_environment_from_interpreter(
    const Interpreter& interp);

} // namespace yv::python
