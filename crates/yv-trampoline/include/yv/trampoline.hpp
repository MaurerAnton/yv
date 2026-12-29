#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::trampoline {

// ============================================================
// Константы Windows-ресурсов и trailer-формата (паритет с uv-trampoline)
// ============================================================

/// Тип бинарных ресурсов Windows PE (RT_RCDATA = 10).
inline constexpr uint32_t RT_RCDATA = 10;

/// Имена ресурсов в PE-образе лаунчера.
inline constexpr const char* RESOURCE_TRAMPOLINE_KIND = "UV_TRAMPOLINE_KIND";
inline constexpr const char* RESOURCE_PYTHON_PATH = "UV_PYTHON_PATH";
inline constexpr const char* RESOURCE_SCRIPT_DATA = "UV_SCRIPT_DATA";

/// Магическая сигнатура trailer'а исполнительного лаунчера ("UVTR").
inline constexpr std::array<char, 4> TRAILER_MAGIC = {'U', 'V', 'T', 'R'};
inline constexpr std::string_view TRAILER_MAGIC_STR = "UVTR";

/// Код типа лаунчера в trailer и PE-ресурсе.
enum class TrampolineKind : uint32_t {
    Script = 1,
    Python = 2,
};

/// Преобразовать числовой код ресурса в TrampolineKind.
std::optional<TrampolineKind> trampoline_kind_from_code(uint32_t code);

/// Преобразовать TrampolineKind в числовой код ресурса.
uint32_t trampoline_kind_to_code(TrampolineKind kind) noexcept;

/// Строковое имя типа для диагностики и отладки.
const char* trampoline_kind_name(TrampolineKind kind) noexcept;

// ============================================================
// Формат trailer'а лаунчера ("UVTR")
// ============================================================
//
// Раскладка хвоста бинарного файла (little-endian):
//   [payload: UTF-8 путь к Python (и/или данные скрипта)]
//   [u32 payload_length]
//   [u32 kind_code]
//   [4 байта "UVTR" (magic)]
//
// Чтение из конца файла даёт однозначную длину payload и тип лаунчера.

/// Разобранное содержимое trailer'а.
struct Trailer {
    TrampolineKind kind{TrampolineKind::Python};
    std::string python_path;
    uint32_t payload_length{0};

    bool operator==(const Trailer&) const = default;
};

/// Размер фиксированного хвоста trailer'а (u32 len + u32 kind + 4-byte magic = 12 байт).
inline constexpr std::size_t TRAILER_FOOTER_SIZE = 12;

/// Добавить trailer в конец бинарного буфера (в little-endian).
void append_trailer(std::string& binary, TrampolineKind kind, std::string_view payload);

/// Добавить trailer в конец вектора байт.
void append_trailer(std::vector<uint8_t>& binary, TrampolineKind kind, std::string_view payload);

/// Проверить, заканчивается ли буфер сигнатурой "UVTR".
bool has_trailer(std::string_view binary) noexcept;
bool has_trailer(const std::vector<uint8_t>& binary) noexcept;

/// Разобрать trailer из байтового буфера (nullopt, если сигнатура отсутствует или битая).
std::optional<Trailer> parse_trailer(std::string_view binary) noexcept;
std::optional<Trailer> parse_trailer(const std::vector<uint8_t>& binary) noexcept;

/// Вернуть срез буфера без хвостового trailer'а (если trailer есть).
std::string_view peel_trailer(std::string_view binary) noexcept;

// ============================================================
// Windows command-line quoting и разбор аргументов (паритет с bounce.rs)
// ============================================================

/// Добавить путь, заключённый в двойные кавычки, по правилам distlib/uv-trampoline:
/// символ `"` внутри пути заменяется на `""""` (закрыть, экранировать, открыть).
void push_quoted_path(std::string& command, std::string_view path);

/// Пропустить один аргумент в командной строке Windows и вернуть оставшийся суффикс.
/// Реализует парсинг C-командной строки MSVC (кавычки и экранированные `\`).
std::string_view skip_one_argument(std::string_view arguments) noexcept;

/// Проверить, является ли исполняемый файл частью виртуального окружения:
/// наличие файла `pyvenv.cfg` в родительском каталоге родителя исполняемого файла.
bool is_virtualenv(const std::filesystem::path& executable);

/// Построить дочернюю командную строку Windows для лаунчера.
/// raw_command_line — исходная командная строка процесса (включая argv[0]);
/// возвращает строку с завершающим '\0'.
std::string build_child_cmdline(const std::filesystem::path& executable_name,
                                TrampolineKind kind,
                                const std::filesystem::path& python_exe,
                                std::string_view raw_command_line);

/// Извлечь python-путь и вид лаунчера из сырых байтов бинарника.
std::optional<Trailer> read_executable_trailer(const std::filesystem::path& path);

// ============================================================
// Обратная совместимость со старым API yv::trampoline
// ============================================================

/// Сгенерировать POSIX shell-скрипт-обёртку для запуска Python (обратная совместимость).
std::string generate_python_launcher(const std::string& python_path);

} // namespace yv::trampoline
