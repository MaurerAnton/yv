#include "yv/trampoline.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace yv::trampoline {

namespace {

/// Записать u32 в little-endian.
void push_u32_le(std::string& out, uint32_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8) & 0xFFu));
    out.push_back(static_cast<char>((v >> 16) & 0xFFu));
    out.push_back(static_cast<char>((v >> 24) & 0xFFu));
}

/// Прочитать u32 в little-endian из позиции `offset`.
uint32_t read_u32_le(std::string_view data, std::size_t offset) noexcept {
    uint32_t v = 0;
    v |= static_cast<uint32_t>(static_cast<uint8_t>(data[offset])) << 0;
    v |= static_cast<uint32_t>(static_cast<uint8_t>(data[offset + 1])) << 8;
    v |= static_cast<uint32_t>(static_cast<uint8_t>(data[offset + 2])) << 16;
    v |= static_cast<uint32_t>(static_cast<uint8_t>(data[offset + 3])) << 24;
    return v;
}

/// Проверить совпадение 4-байтовой сигнатуры в конце буфера.
bool ends_with_magic(std::string_view binary) noexcept {
    if (binary.size() < TRAILER_MAGIC.size()) {
        return false;
    }
    std::size_t pos = binary.size() - TRAILER_MAGIC.size();
    return std::memcmp(binary.data() + pos, TRAILER_MAGIC.data(), TRAILER_MAGIC.size()) == 0;
}

} // namespace

std::optional<TrampolineKind> trampoline_kind_from_code(uint32_t code) {
    switch (code) {
        case 1: return TrampolineKind::Script;
        case 2: return TrampolineKind::Python;
        default: return std::nullopt;
    }
}

uint32_t trampoline_kind_to_code(TrampolineKind kind) noexcept {
    switch (kind) {
        case TrampolineKind::Script: return 1;
        case TrampolineKind::Python: return 2;
    }
    return 0;
}

const char* trampoline_kind_name(TrampolineKind kind) noexcept {
    switch (kind) {
        case TrampolineKind::Script: return "Script";
        case TrampolineKind::Python: return "Python";
    }
    return "Unknown";
}

// ============================================================
// Trailer "UVTR"
// ============================================================

void append_trailer(std::string& binary, TrampolineKind kind, std::string_view payload) {
    // Добавляем payload, затем u32 LE длину, u32 LE код типа, и 4 байта магической сигнатуры.
    binary.append(payload.data(), payload.size());
    push_u32_le(binary, static_cast<uint32_t>(payload.size()));
    push_u32_le(binary, trampoline_kind_to_code(kind));
    binary.append(TRAILER_MAGIC.data(), TRAILER_MAGIC.size());
}

void append_trailer(std::vector<uint8_t>& binary, TrampolineKind kind, std::string_view payload) {
    binary.insert(binary.end(), payload.begin(), payload.end());
    uint32_t len = static_cast<uint32_t>(payload.size());
    uint32_t code = trampoline_kind_to_code(kind);
    binary.push_back(static_cast<uint8_t>(len & 0xFFu));
    binary.push_back(static_cast<uint8_t>((len >> 8) & 0xFFu));
    binary.push_back(static_cast<uint8_t>((len >> 16) & 0xFFu));
    binary.push_back(static_cast<uint8_t>((len >> 24) & 0xFFu));
    binary.push_back(static_cast<uint8_t>(code & 0xFFu));
    binary.push_back(static_cast<uint8_t>((code >> 8) & 0xFFu));
    binary.push_back(static_cast<uint8_t>((code >> 16) & 0xFFu));
    binary.push_back(static_cast<uint8_t>((code >> 24) & 0xFFu));
    for (char c : TRAILER_MAGIC) {
        binary.push_back(static_cast<uint8_t>(c));
    }
}

bool has_trailer(std::string_view binary) noexcept {
    return ends_with_magic(binary);
}

bool has_trailer(const std::vector<uint8_t>& binary) noexcept {
    if (binary.empty()) {
        return false;
    }
    return ends_with_magic(std::string_view(
        reinterpret_cast<const char*>(binary.data()), binary.size()));
}

std::optional<Trailer> parse_trailer(std::string_view binary) noexcept {
    if (binary.size() < TRAILER_FOOTER_SIZE) {
        return std::nullopt;
    }
    if (!ends_with_magic(binary)) {
        return std::nullopt;
    }

    // Хвост: [... payload ...][u32 len][u32 kind]["UVTR"].
    std::size_t footer_start = binary.size() - TRAILER_FOOTER_SIZE;
    uint32_t payload_len = read_u32_le(binary, footer_start);
    uint32_t kind_code = read_u32_le(binary, footer_start + 4);

    auto kind = trampoline_kind_from_code(kind_code);
    if (!kind.has_value()) {
        return std::nullopt;
    }

    if (static_cast<std::size_t>(payload_len) > footer_start) {
        return std::nullopt;
    }
    std::size_t payload_start = footer_start - static_cast<std::size_t>(payload_len);

    Trailer result;
    result.kind = *kind;
    result.payload_length = payload_len;
    result.python_path.assign(binary.substr(payload_start, payload_len));
    return result;
}

std::optional<Trailer> parse_trailer(const std::vector<uint8_t>& binary) noexcept {
    if (binary.empty()) {
        return std::nullopt;
    }
    return parse_trailer(std::string_view(
        reinterpret_cast<const char*>(binary.data()), binary.size()));
}

std::string_view peel_trailer(std::string_view binary) noexcept {
    auto trailer = parse_trailer(binary);
    if (!trailer.has_value()) {
        return binary;
    }
    return binary.substr(0, binary.size() - TRAILER_FOOTER_SIZE - trailer->payload_length);
}

// ============================================================
// Windows command-line quoting (паритет с uv-trampoline/src/bounce.rs)
// ============================================================

void push_quoted_path(std::string& command, std::string_view path) {
    command.push_back('"');
    for (char ch : path) {
        if (ch == '"') {
            // Три двойные кавычки: закрытие участка, литерал кавычки и открытие нового участка.
            command.append(R"(""")");
        } else {
            command.push_back(ch);
        }
    }
    command.push_back('"');
}

std::string_view skip_one_argument(std::string_view arguments) noexcept {
    bool quoted = false;
    std::size_t offset = 0;
    std::size_t i = 0;

    // Реализация парсинга C-командной строки (MSVC):
    // учитывает переключение кавычек и экранированные обратные слеши.
    while (i < arguments.size()) {
        char ch = arguments[i];
        ++i;
        if (ch == '"') {
            quoted = !quoted;
        } else if (ch == '\\') {
            if (i < arguments.size() &&
                (arguments[i] == '"' || arguments[i] == '\\')) {
                ++offset;
                ++i;
            }
        } else {
            if (std::isspace(static_cast<unsigned char>(ch)) && !quoted) {
                break;
            }
        }
        ++offset;
    }
    if (offset > arguments.size()) {
        return {};
    }
    return arguments.substr(offset);
}

bool is_virtualenv(const std::filesystem::path& executable) {
    std::error_code ec;
    auto parent = executable.parent_path();
    if (parent.empty()) {
        return false;
    }
    auto grandparent = parent.parent_path();
    if (grandparent.empty()) {
        return false;
    }
    return std::filesystem::is_regular_file(grandparent / "pyvenv.cfg", ec);
}

std::string build_child_cmdline(const std::filesystem::path& executable_name,
                                TrampolineKind kind,
                                const std::filesystem::path& python_exe,
                                std::string_view raw_command_line) {
    std::string child;
    push_quoted_path(child, python_exe.string());

    // Для Script-лаунчера повторно передаём полный путь к исполняемому файлу,
    // чтобы Python находил zip-архив скрипта даже при вызове по голому имени из PATH.
    if (kind == TrampolineKind::Script) {
        child.push_back(' ');
        push_quoted_path(child, executable_name.string());
    }

    // Отбрасываем argv[0] из исходной командной строки и подставляем остаток аргументов.
    std::string_view rest = skip_one_argument(raw_command_line);
    child.append(rest.data(), rest.size());
    child.push_back('\0');
    return child;
}

std::optional<Trailer> read_executable_trailer(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    std::vector<char> buf((std::istreambuf_iterator<char>(file)),
                          std::istreambuf_iterator<char>());
    if (buf.empty()) {
        return std::nullopt;
    }
    return parse_trailer(std::string_view(buf.data(), buf.size()));
}

// ============================================================
// Обратная совместимость
// ============================================================

std::string generate_python_launcher(const std::string& python_path) {
    return "#!/bin/sh\nexec " + python_path + " \"$@\"\n";
}

} // namespace yv::trampoline
