#pragma once

#include "yv/fs.hpp"
#include "yv/trampoline.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::trampoline_builder {

namespace fs = std::filesystem;

// ============================================================
// Типы оконного режима и вида лаунчера (паритет с uv-trampoline-builder)
// ============================================================

/// Режим окна Windows-лаунчера.
enum class WindowMode {
    Console,
    Windowed,
};

/// Вид создаваемого Windows-лаунчера.
enum class LauncherKind {
    Python,
    Script,
    GuiScript,
    ConsoleScript,
};

/// Числовой код ресурса/трейлера для LauncherKind.
uint32_t launcher_kind_to_code(LauncherKind kind) noexcept;

/// Преобразовать код из PE-ресурса в LauncherKind.
std::optional<LauncherKind> launcher_kind_from_code(uint32_t code) noexcept;

/// Строковое имя вида лаунчера.
const char* launcher_kind_name(LauncherKind kind) noexcept;

// ============================================================
// Ошибки построения лаунчера (паритет с uv-trampoline-builder::Error)
// ============================================================

enum class BuilderErrorKind {
    Io,
    InvalidPath,
    UnsupportedWindowsArch,
    NotWindows,
    UnprocessableMetadata,
    ResourceTooLarge,
    WriteResources,
    PeRead,
    PeWrite,
};

/// Ошибка сборки или чтения Windows-лаунчера.
struct BuilderError {
    BuilderErrorKind kind{BuilderErrorKind::Io};
    std::string message;
    fs::path path;

    std::string to_string() const;
};

template <typename T>
using BuilderResult = std::variant<T, BuilderError>;

// ============================================================
// Launcher (паритет с uv_trampoline_builder::Launcher)
// ============================================================

/// Метаданные и бинарный образ Windows trampoline-лаунчера.
struct Launcher {
    LauncherKind kind{LauncherKind::Python};
    fs::path python_path;
    std::optional<std::vector<uint8_t>> script_data;

    /// Попытаться прочитать метаданные лаунчера из PE-файла (или хвостового UVTR trailer'а).
    /// Возвращает nullopt, если файл не является trampoline-лаунчером,
    /// и BuilderError(UnprocessableMetadata) при повреждённых метаданных.
    static std::optional<Launcher> try_from_path(const fs::path& path);

    /// Прочитать лаунчер из файла с различением I/O ошибок и повреждённых метаданных.
    static BuilderResult<Launcher> read_from_file(const fs::path& path);

    /// Записать лаунчер в файл (на Windows — с внедрением PE-ресурсов; на любой платформе — валидный PE + трейлер).
    BuilderResult<bool> write_to_file(const fs::path& file_path, bool is_gui = false) const;

    /// Сериализовать лаунчер в байтовый PE-образ (с ресурсами RT_RCDATA и "UVTR" trailer'ом).
    BuilderResult<std::vector<uint8_t>> to_bytes(bool is_gui = false) const;

    /// Вернуть копию с заменённым путём к Python.
    Launcher with_python_path(const fs::path& path) const {
        Launcher copy = *this;
        copy.python_path = path;
        return copy;
    }
};

// ============================================================
// Фабричные функции Windows-лаунчеров
// ============================================================

/// Создать Windows script-лаунчер (минимальный PE-исполняемый файл + zip-полезная нагрузка __main__.py).
BuilderResult<std::vector<uint8_t>> windows_script_launcher(
    std::string_view launcher_python_script,
    bool is_gui,
    const fs::path& python_executable);

/// Создать Windows Python-лаунчер (прокси-исполняемый файл, аналог symlink на python).
BuilderResult<std::vector<uint8_t>> windows_python_launcher(
    const fs::path& python_executable,
    WindowMode window_mode);

/// Создать Windows GUI Python-лаунчер (Windowed-режим).
BuilderResult<std::vector<uint8_t>> windows_gui_launcher(
    const fs::path& python_executable);

/// Создать Windows Console Python-лаунчер.
BuilderResult<std::vector<uint8_t>> windows_console_launcher(
    const fs::path& python_executable);

// ============================================================
// Нормализация PE-меток времени и GUID отладки
// (паритет с uv-trampoline-builder/src/bin/normalize-pe-timestamps.rs)
// ============================================================

/// Обнулить недетерминированные поля PE-образа для побайтовой воспроизводимости:
/// - COFF header TimeDateStamp
/// - каждый IMAGE_DEBUG_DIRECTORY TimeDateStamp
/// - CodeView PDB70 Signature (GUID) и Age
/// Возвращает BuilderResult<bool> (true при успехе).
BuilderResult<bool> normalize_pe_timestamps_in_place(std::vector<uint8_t>& data);

/// Нормализовать PE-файл на диске (перезаписать с обнулёнными метками).
BuilderResult<bool> normalize_pe_timestamps_file(const fs::path& path);

// ============================================================
// Вспомогательные PE/ZIP операции (публичные для тестирования)
// ============================================================

/// Записать PE RT_RCDATA ресурсы в образ лаунчера.
BuilderResult<std::vector<uint8_t>> write_pe_resources(
    const std::vector<uint8_t>& launcher_data,
    const std::vector<std::pair<std::string, std::string>>& resources);

/// Прочитать ресурс RT_RCDATA по имени из PE-образа (если имеется).
std::optional<std::string> read_pe_resource(
    const std::vector<uint8_t>& pe_data,
    std::string_view resource_name);

/// Собрать ZIP-архив с одним файлом `__main__.py` (метод Stored, без сжатия).
std::vector<uint8_t> build_stored_zip_main_py(std::string_view script_content);

// ============================================================
// Обратная совместимость со старым API yv::trampoline_builder
// ============================================================

/// Создать исполняемый лаунчер по пути `output` для `python_path`.
bool build_launcher(const fs::path& output, const std::string& python_path);

} // namespace yv::trampoline_builder
