#include "yv/trampoline_builder.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace yv::trampoline_builder {

namespace {

/// Чтение little-endian u16 из буфера.
bool read_u16_le(const std::vector<uint8_t>& buf, std::size_t off, uint16_t& out) {
    if (off + 2 > buf.size()) return false;
    out = static_cast<uint16_t>(buf[off]) | (static_cast<uint16_t>(buf[off + 1]) << 8);
    return true;
}

/// Чтение little-endian u32 из буфера.
bool read_u32_le(const std::vector<uint8_t>& buf, std::size_t off, uint32_t& out) {
    if (off + 4 > buf.size()) return false;
    out = static_cast<uint32_t>(buf[off]) |
          (static_cast<uint32_t>(buf[off + 1]) << 8) |
          (static_cast<uint32_t>(buf[off + 2]) << 16) |
          (static_cast<uint32_t>(buf[off + 3]) << 24);
    return true;
}

/// Запись little-endian u16 в буфер по смещению.
void write_u16_le(std::vector<uint8_t>& buf, std::size_t off, uint16_t v) {
    if (off + 2 > buf.size()) return;
    buf[off] = static_cast<uint8_t>(v & 0xFFu);
    buf[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

/// Запись little-endian u32 в буфер по смещению.
void write_u32_le(std::vector<uint8_t>& buf, std::size_t off, uint32_t v) {
    if (off + 4 > buf.size()) return;
    buf[off] = static_cast<uint8_t>(v & 0xFFu);
    buf[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    buf[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    buf[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

/// Добавить little-endian u16 в вектор.
void push_u16_le(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

/// Добавить little-endian u32 в вектор.
void push_u32_le(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

// ── Минимальный валидный PE32+ образ ──────────────────────────────────────

/// Собрать минимальный валидный PE32+ образ (DOS + PE + Optional Header + 1 секция .rdata).
struct PeLayout {
    static constexpr std::size_t DOS_HEADER_SIZE = 0x40;
    static constexpr std::size_t PE_POINTER = 0x80;
    static constexpr std::size_t PE_SIG_SIZE = 4;
    static constexpr std::size_t COFF_HEADER_SIZE = 20;
    static constexpr std::size_t OPT_HEADER_SIZE = 240; // PE32+
    static constexpr std::size_t SECTION_HEADER_SIZE = 40;
    static constexpr std::size_t HEADERS_SIZE = 0x200;
    static constexpr uint32_t SECTION_RVA = 0x1000;
    static constexpr std::size_t SECTION_FILE_OFFSET = 0x200;
};

/// Построить базовый PE32+ образ с секцией `.rdata`, содержащей указанный блок ресурсов.
std::vector<uint8_t> build_base_pe_image(const std::vector<uint8_t>& rdata) {
    std::size_t raw_size = ((rdata.size() + 0x1FFu) / 0x200u) * 0x200u;
    if (raw_size == 0) raw_size = 0x200u;

    std::vector<uint8_t> pe(PeLayout::HEADERS_SIZE + raw_size, 0);

    // DOS-заголовок: "MZ" и указатель на PE header (e_lfanew).
    pe[0] = 'M';
    pe[1] = 'Z';
    write_u32_le(pe, 0x3C, static_cast<uint32_t>(PeLayout::PE_POINTER));

    std::size_t pe_off = PeLayout::PE_POINTER;
    // Сигнатура PE\0\0.
    pe[pe_off + 0] = 'P';
    pe[pe_off + 1] = 'E';
    pe[pe_off + 2] = 0;
    pe[pe_off + 3] = 0;

    // COFF File Header:
    // Machine = IMAGE_FILE_MACHINE_AMD64 (0x8664)
    write_u16_le(pe, pe_off + 4, 0x8664u);
    // NumberOfSections = 1
    write_u16_le(pe, pe_off + 6, 1u);
    // TimeDateStamp = 0 (детерминированно)
    write_u32_le(pe, pe_off + 8, 0u);
    // PointerToSymbolTable = 0, NumberOfSymbols = 0
    write_u32_le(pe, pe_off + 12, 0u);
    write_u32_le(pe, pe_off + 16, 0u);
    // SizeOfOptionalHeader = 240, Characteristics = IMAGE_FILE_EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE
    write_u16_le(pe, pe_off + 20, static_cast<uint16_t>(PeLayout::OPT_HEADER_SIZE));
    write_u16_le(pe, pe_off + 22, 0x0022u);

    // Optional Header PE32+:
    std::size_t opt_off = pe_off + PeLayout::PE_SIG_SIZE + PeLayout::COFF_HEADER_SIZE;
    // Magic = 0x20B (PE32+)
    write_u16_le(pe, opt_off + 0, 0x020Bu);
    // AddressOfEntryPoint = SECTION_RVA
    write_u32_le(pe, opt_off + 16, PeLayout::SECTION_RVA);
    // ImageBase = 0x140000000 -> младшие 32 бита при нулевом старшем слове
    write_u32_le(pe, opt_off + 24, 0x00400000u);
    // SectionAlignment = 0x1000, FileAlignment = 0x200
    write_u32_le(pe, opt_off + 32, 0x1000u);
    write_u32_le(pe, opt_off + 36, 0x200u);
    // SizeOfImage = 0x1000 + aligned section, SizeOfHeaders = 0x200
    write_u32_le(pe, opt_off + 56, static_cast<uint32_t>(PeLayout::SECTION_RVA + ((rdata.size() + 0xFFFu) / 0x1000u) * 0x1000u));
    write_u32_le(pe, opt_off + 60, static_cast<uint32_t>(PeLayout::HEADERS_SIZE));
    // Subsystem = 3 (CUI console)
    write_u16_le(pe, opt_off + 68, 3u);
    // NumberOfRvaAndSizes = 16
    write_u32_le(pe, opt_off + 108, 16u);

    // Секция .rdata
    std::size_t sec_off = opt_off + PeLayout::OPT_HEADER_SIZE;
    const char sec_name[8] = {'.', 'r', 'd', 'a', 't', 'a', 0, 0};
    std::memcpy(pe.data() + sec_off, sec_name, 8);
    write_u32_le(pe, sec_off + 8, static_cast<uint32_t>(rdata.size())); // VirtualSize
    write_u32_le(pe, sec_off + 12, PeLayout::SECTION_RVA);              // VirtualAddress
    write_u32_le(pe, sec_off + 16, static_cast<uint32_t>(raw_size));    // SizeOfRawData
    write_u32_le(pe, sec_off + 20, static_cast<uint32_t>(PeLayout::SECTION_FILE_OFFSET)); // PointerToRawData
    write_u32_le(pe, sec_off + 36, 0x40000040u);                        // Readable data

    // Копируем .rdata в файл по смещению SECTION_FILE_OFFSET.
    if (!rdata.empty()) {
        std::memcpy(pe.data() + PeLayout::SECTION_FILE_OFFSET, rdata.data(), rdata.size());
    }
    return pe;
}

/// Транслировать RVA в файловое смещение по таблице секций PE-образа.
std::optional<std::size_t> pe_rva_to_file_offset(const std::vector<uint8_t>& data,
                                                 uint32_t rva) {
    if (data.size() < 0x40 || data[0] != 'M' || data[1] != 'Z') {
        return std::nullopt;
    }
    uint32_t pe_off = 0;
    if (!read_u32_le(data, 0x3C, pe_off)) return std::nullopt;
    if (pe_off + 24 > data.size()) return std::nullopt;

    uint16_t num_sections = 0;
    uint16_t opt_header_size = 0;
    if (!read_u16_le(data, pe_off + 6, num_sections)) return std::nullopt;
    if (!read_u16_le(data, pe_off + 20, opt_header_size)) return std::nullopt;

    std::size_t sec_table_off = pe_off + 24 + opt_header_size;
    for (uint16_t i = 0; i < num_sections; ++i) {
        std::size_t sec = sec_table_off + static_cast<std::size_t>(i) * 40;
        uint32_t virt_size = 0, virt_addr = 0, raw_size = 0, raw_ptr = 0;
        if (!read_u32_le(data, sec + 8, virt_size)) return std::nullopt;
        if (!read_u32_le(data, sec + 12, virt_addr)) return std::nullopt;
        if (!read_u32_le(data, sec + 16, raw_size)) return std::nullopt;
        if (!read_u32_le(data, sec + 20, raw_ptr)) return std::nullopt;
        uint32_t span = std::max(virt_size, raw_size);
        if (rva >= virt_addr && rva < virt_addr + span) {
            return static_cast<std::size_t>(rva - virt_addr + raw_ptr);
        }
    }
    return std::nullopt;
}

/// Прочитать строку UTF-16LE из буфера (используется в именах ресурсов PE).
bool read_utf16le_string(const std::vector<uint8_t>& data, std::size_t off,
                         std::string& out) {
    if (off + 2 > data.size()) return false;
    uint16_t len = 0;
    read_u16_le(data, off, len);
    off += 2;
    if (off + static_cast<std::size_t>(len) * 2 > data.size()) return false;
    out.clear();
    out.reserve(len);
    for (uint16_t i = 0; i < len; ++i) {
        uint16_t ch = static_cast<uint16_t>(data[off + i * 2]) |
                      (static_cast<uint16_t>(data[off + i * 2 + 1]) << 8);
        if (ch < 0x80) {
            out.push_back(static_cast<char>(ch));
        } else {
            out.push_back('?');
        }
    }
    return true;
}

/// Построить начало секции .rdata с таблицей ресурсов RT_RCDATA:
/// корневой каталог (1 ID-запись: RT_RCDATA) -> каталог имён -> каталог языков (ID 0) -> DataEntry.
std::vector<uint8_t> build_rcdata_section(
    const std::vector<std::pair<std::string, std::string>>& resources,
    uint32_t& out_res_dir_rva,
    uint32_t& out_res_dir_size) {
    // Раскладка секции .rdata (относительно начала секции, RVA = 0x1000):
    // 0x000: Root Resource Directory (16 байт + 1 entry = 24 байта)
    // 0x018: Named RCData Directory (16 + N*8 байт)
    // ...   : N Language Directories (16 + 1*8 = 24 байта каждый)
    // ...   : Name strings (UTF-16LE) с выравниванием по 2 байтам
    // ...   : Data Entries (16 байт каждый)
    // ...   : Resource payload bytes с выравниванием по 4 байтам
    constexpr uint32_t kSectionRva = PeLayout::SECTION_RVA;
    const std::size_t n = resources.size();

    std::size_t root_dir_off = 0;
    std::size_t named_dir_off = 24;
    std::size_t lang_dirs_off = named_dir_off + 16 + n * 8;
    std::size_t names_off = lang_dirs_off + n * 24;

    std::vector<std::size_t> name_offs(n);
    std::size_t cursor = names_off;
    for (std::size_t i = 0; i < n; ++i) {
        name_offs[i] = cursor;
        cursor += 2 + resources[i].first.size() * 2;
    }
    if (cursor % 4 != 0) cursor += 4 - (cursor % 4);

    std::size_t data_entries_off = cursor;
    cursor += n * 16;

    std::vector<std::size_t> payload_offs(n);
    for (std::size_t i = 0; i < n; ++i) {
        payload_offs[i] = cursor;
        cursor += resources[i].second.size();
        if (cursor % 4 != 0) cursor += 4 - (cursor % 4);
    }

    std::vector<uint8_t> sec(cursor, 0);

    // Root Directory (1 ID entry: RT_RCDATA -> Named RCData Directory).
    write_u16_le(sec, root_dir_off + 4, 0); // NumberOfNamedEntries
    write_u16_le(sec, root_dir_off + 6, 1); // NumberOfIdEntries
    std::size_t entry0 = root_dir_off + 16;
    write_u32_le(sec, entry0 + 0, yv::trampoline::RT_RCDATA);
    write_u32_le(sec, entry0 + 4, static_cast<uint32_t>(0x80000000u | named_dir_off));

    // Named RCData Directory (N named entries).
    write_u16_le(sec, named_dir_off + 4, static_cast<uint16_t>(n));
    write_u16_le(sec, named_dir_off + 6, 0);
    for (std::size_t i = 0; i < n; ++i) {
        std::size_t e = named_dir_off + 16 + i * 8;
        write_u32_le(sec, e + 0, static_cast<uint32_t>(0x80000000u | name_offs[i]));
        write_u32_le(sec, e + 4, static_cast<uint32_t>(0x80000000u | (lang_dirs_off + i * 24)));
    }

    // Каталоги языков (по одной ID-записи: язык 0 -> DataEntry).
    for (std::size_t i = 0; i < n; ++i) {
        std::size_t ld = lang_dirs_off + i * 24;
        write_u16_le(sec, ld + 4, 0);
        write_u16_le(sec, ld + 6, 1);
        write_u32_le(sec, ld + 16 + 0, 0); // нейтральный язык = 0
        write_u32_le(sec, ld + 16 + 4, static_cast<uint32_t>(data_entries_off + i * 16));
    }

    // Строки имён в UTF-16LE.
    for (std::size_t i = 0; i < n; ++i) {
        std::size_t off = name_offs[i];
        write_u16_le(sec, off, static_cast<uint16_t>(resources[i].first.size()));
        off += 2;
        for (char ch : resources[i].first) {
            sec[off++] = static_cast<uint8_t>(ch);
            sec[off++] = 0;
        }
    }

    // Data Entries (16 байт: RVA, Size, Codepage=0, Reserved=0).
    for (std::size_t i = 0; i < n; ++i) {
        std::size_t de = data_entries_off + i * 16;
        write_u32_le(sec, de + 0, static_cast<uint32_t>(kSectionRva + payload_offs[i]));
        write_u32_le(sec, de + 4, static_cast<uint32_t>(resources[i].second.size()));
    }

    // Сами данные ресурсов.
    for (std::size_t i = 0; i < n; ++i) {
        if (!resources[i].second.empty()) {
            std::memcpy(sec.data() + payload_offs[i], resources[i].second.data(),
                        resources[i].second.size());
        }
    }

    out_res_dir_rva = kSectionRva;
    out_res_dir_size = static_cast<uint32_t>(cursor);
    return sec;
}

} // namespace

// ============================================================
// BuilderError / LauncherKind helpers
// ============================================================

std::string BuilderError::to_string() const {
    if (!message.empty()) {
        return message;
    }
    switch (kind) {
        case BuilderErrorKind::Io: return "I/O error";
        case BuilderErrorKind::InvalidPath: return "Failed to parse executable path";
        case BuilderErrorKind::UnsupportedWindowsArch:
            return "Unable to create Windows launcher for: unsupported architecture";
        case BuilderErrorKind::NotWindows:
            return "Unable to create Windows launcher on non-Windows platform";
        case BuilderErrorKind::UnprocessableMetadata:
            return "Cannot process launcher metadata from resource";
        case BuilderErrorKind::ResourceTooLarge:
            return "Resources over 2^32 bytes are not supported";
        case BuilderErrorKind::WriteResources:
            return "Failed to update Windows PE resources";
        case BuilderErrorKind::PeRead: return "Failed to parse Windows PE image";
        case BuilderErrorKind::PeWrite: return "Failed to update Windows PE resources";
    }
    return "Unknown launcher builder error";
}

uint32_t launcher_kind_to_code(LauncherKind kind) noexcept {
    switch (kind) {
        case LauncherKind::Script:
        case LauncherKind::GuiScript:
        case LauncherKind::ConsoleScript:
            return 1; // Script
        case LauncherKind::Python:
            return 2; // Python
    }
    return 0;
}

std::optional<LauncherKind> launcher_kind_from_code(uint32_t code) noexcept {
    switch (code) {
        case 1: return LauncherKind::Script;
        case 2: return LauncherKind::Python;
        default: return std::nullopt;
    }
}

const char* launcher_kind_name(LauncherKind kind) noexcept {
    switch (kind) {
        case LauncherKind::Python: return "Python";
        case LauncherKind::Script: return "Script";
        case LauncherKind::GuiScript: return "GuiScript";
        case LauncherKind::ConsoleScript: return "ConsoleScript";
    }
    return "Unknown";
}

// ============================================================
// PE Resource чтение/запись и нормализация меток времени
// ============================================================

BuilderResult<std::vector<uint8_t>> write_pe_resources(
    const std::vector<uint8_t>& launcher_data,
    const std::vector<std::pair<std::string, std::string>>& resources) {
    for (const auto& [name, val] : resources) {
        (void)name;
        if (val.size() > 0xFFFFFFFFULL) {
            return BuilderError{BuilderErrorKind::ResourceTooLarge,
                                "Resources over 2^32 bytes are not supported", {}};
        }
    }

    // Если передан реальный Windows PE-образ, обновляем секцию .rdata с таблицей RT_RCDATA.
    if (launcher_data.size() >= 0x40 && launcher_data[0] == 'M' && launcher_data[1] == 'Z') {
        uint32_t res_rva = 0, res_size = 0;
        std::vector<uint8_t> sec = build_rcdata_section(resources, res_rva, res_size);
        std::vector<uint8_t> pe = build_base_pe_image(sec);

        // Прописываем DataDirectory[2] (Resource Table) в Optional Header.
        uint32_t pe_off = 0;
        read_u32_le(pe, 0x3C, pe_off);
        std::size_t opt_off = pe_off + 4 + 20;
        // В PE32+ таблица DataDirectory начинается со смещения 112 (0x70), индекс 2 = 112 + 16.
        write_u32_le(pe, opt_off + 112 + 2 * 8, res_rva);
        write_u32_le(pe, opt_off + 112 + 2 * 8 + 4, res_size);
        return pe;
    }

    return BuilderError{BuilderErrorKind::PeRead, "Failed to parse Windows PE image", {}};
}

std::optional<std::string> read_pe_resource(
    const std::vector<uint8_t>& pe_data,
    std::string_view resource_name) {
    if (pe_data.size() < 0x40 || pe_data[0] != 'M' || pe_data[1] != 'Z') {
        return std::nullopt;
    }
    uint32_t pe_off = 0;
    if (!read_u32_le(pe_data, 0x3C, pe_off)) return std::nullopt;
    if (pe_off + 24 > pe_data.size()) return std::nullopt;

    uint16_t magic = 0;
    if (!read_u16_le(pe_data, pe_off + 24, magic)) return std::nullopt;
    std::size_t data_dir_off = (magic == 0x20Bu) ? (pe_off + 24 + 112) : (pe_off + 24 + 96);

    // DataDirectory[2]: Resource Table.
    uint32_t res_rva = 0, res_size = 0;
    if (!read_u32_le(pe_data, data_dir_off + 2 * 8, res_rva)) return std::nullopt;
    if (!read_u32_le(pe_data, data_dir_off + 2 * 8 + 4, res_size)) return std::nullopt;
    if (res_rva == 0 || res_size == 0) return std::nullopt;

    auto root_off_opt = pe_rva_to_file_offset(pe_data, res_rva);
    if (!root_off_opt.has_value()) return std::nullopt;
    std::size_t root = *root_off_opt;

    uint16_t num_named = 0, num_id = 0;
    read_u16_le(pe_data, root + 4, num_named);
    read_u16_le(pe_data, root + 6, num_id);

    // Ищем запись RT_RCDATA (ID = 10) в корневом каталоге.
    std::optional<std::size_t> rcdata_dir_off;
    for (uint16_t i = 0; i < static_cast<uint16_t>(num_named + num_id); ++i) {
        std::size_t e = root + 16 + static_cast<std::size_t>(i) * 8;
        uint32_t name_or_id = 0, data_or_subdir = 0;
        if (!read_u32_le(pe_data, e, name_or_id) || !read_u32_le(pe_data, e + 4, data_or_subdir)) {
            continue;
        }
        if ((name_or_id & 0x80000000u) == 0 && name_or_id == yv::trampoline::RT_RCDATA &&
            (data_or_subdir & 0x80000000u) != 0) {
            auto off = pe_rva_to_file_offset(pe_data, res_rva + (data_or_subdir & 0x7FFFFFFFu));
            if (off.has_value()) {
                rcdata_dir_off = *off;
                break;
            }
        }
    }
    if (!rcdata_dir_off.has_value()) return std::nullopt;

    std::size_t dir = *rcdata_dir_off;
    uint16_t n_named = 0, n_id = 0;
    read_u16_le(pe_data, dir + 4, n_named);
    read_u16_le(pe_data, dir + 6, n_id);

    // Ищем именованную запись ресурса.
    std::optional<std::size_t> lang_dir_off;
    for (uint16_t i = 0; i < n_named; ++i) {
        std::size_t e = dir + 16 + static_cast<std::size_t>(i) * 8;
        uint32_t name_field = 0, subdir_field = 0;
        if (!read_u32_le(pe_data, e, name_field) || !read_u32_le(pe_data, e + 4, subdir_field)) {
            continue;
        }
        if ((name_field & 0x80000000u) == 0) continue;
        auto name_off_opt = pe_rva_to_file_offset(pe_data, res_rva + (name_field & 0x7FFFFFFFu));
        if (!name_off_opt.has_value()) continue;
        std::string found_name;
        if (!read_utf16le_string(pe_data, *name_off_opt, found_name)) continue;
        if (found_name == resource_name && (subdir_field & 0x80000000u) != 0) {
            auto off = pe_rva_to_file_offset(pe_data, res_rva + (subdir_field & 0x7FFFFFFFu));
            if (off.has_value()) {
                lang_dir_off = *off;
                break;
            }
        }
    }
    if (!lang_dir_off.has_value()) return std::nullopt;

    // Берём первую запись языка -> DataEntry.
    std::size_t ld = *lang_dir_off;
    uint16_t ld_named = 0, ld_id = 0;
    read_u16_le(pe_data, ld + 4, ld_named);
    read_u16_le(pe_data, ld + 6, ld_id);
    if (ld_named + ld_id == 0) return std::nullopt;

    uint32_t lang_name = 0, data_entry_rel = 0;
    if (!read_u32_le(pe_data, ld + 16, lang_name) ||
        !read_u32_le(pe_data, ld + 16 + 4, data_entry_rel)) {
        return std::nullopt;
    }
    if ((data_entry_rel & 0x80000000u) != 0) return std::nullopt;

    auto de_off_opt = pe_rva_to_file_offset(pe_data, res_rva + data_entry_rel);
    if (!de_off_opt.has_value()) return std::nullopt;

    uint32_t data_rva = 0, data_size = 0;
    if (!read_u32_le(pe_data, *de_off_opt, data_rva) ||
        !read_u32_le(pe_data, *de_off_opt + 4, data_size)) {
        return std::nullopt;
    }
    auto payload_off_opt = pe_rva_to_file_offset(pe_data, data_rva);
    if (!payload_off_opt.has_value()) return std::nullopt;
    std::size_t poff = *payload_off_opt;
    if (poff + data_size > pe_data.size()) return std::nullopt;

    return std::string(reinterpret_cast<const char*>(pe_data.data() + poff), data_size);
}

// ============================================================
// Нормализация меток времени PE (паритет с normalize-pe-timestamps.rs)
// ============================================================

BuilderResult<bool> normalize_pe_timestamps_in_place(std::vector<uint8_t>& data) {
    if (data.size() < 0x40 || data[0] != 'M' || data[1] != 'Z') {
        return BuilderError{BuilderErrorKind::PeRead, "Invalid PE DOS header", {}};
    }
    uint32_t pe_off = 0;
    if (!read_u32_le(data, 0x3C, pe_off)) {
        return BuilderError{BuilderErrorKind::PeRead, "Failed to read PE pointer", {}};
    }
    if (pe_off + 24 > data.size() ||
        data[pe_off] != 'P' || data[pe_off + 1] != 'E' ||
        data[pe_off + 2] != 0 || data[pe_off + 3] != 0) {
        return BuilderError{BuilderErrorKind::PeRead, "Invalid PE signature", {}};
    }

    // COFF header TimeDateStamp находится по смещению pe_off + 8 (4 + 4).
    std::size_t coff_timestamp_offset = static_cast<std::size_t>(pe_off) + 8;
    if (coff_timestamp_offset + 4 > data.size()) {
        return BuilderError{BuilderErrorKind::PeRead, "Truncated COFF header", {}};
    }
    write_u32_le(data, coff_timestamp_offset, 0);

    // Разбираем Optional Header для поиска DataDirectory[6] (Debug Table).
    uint16_t opt_size = 0;
    read_u16_le(data, pe_off + 20, opt_size);
    std::size_t opt_off = static_cast<std::size_t>(pe_off) + 24;
    if (opt_off + opt_size > data.size() || opt_size < 120) {
        return true;
    }
    uint16_t opt_magic = 0;
    read_u16_le(data, opt_off, opt_magic);
    // PE32 = 0x10B (DataDirectory на +96), PE32+ = 0x20B (DataDirectory на +112).
    std::size_t data_dir_off = opt_off + ((opt_magic == 0x20Bu) ? 112 : 96);

    // DataDirectory[6] = Debug Directory.
    uint32_t dbg_rva = 0, dbg_size = 0;
    if (!read_u32_le(data, data_dir_off + 6 * 8, dbg_rva) ||
        !read_u32_le(data, data_dir_off + 6 * 8 + 4, dbg_size)) {
        return true;
    }
    if (dbg_rva == 0 || dbg_size == 0) {
        return true;
    }

    auto dbg_off_opt = pe_rva_to_file_offset(data, dbg_rva);
    if (!dbg_off_opt.has_value()) {
        return BuilderError{BuilderErrorKind::PeRead, "Cannot resolve debug directory RVA", {}};
    }

    constexpr std::size_t kImageDebugDirectorySize = 28;
    std::size_t num_entries = dbg_size / kImageDebugDirectorySize;
    std::size_t dbg_off = *dbg_off_opt;
    for (std::size_t i = 0; i < num_entries; ++i) {
        std::size_t entry_off = dbg_off + i * kImageDebugDirectorySize;
        if (entry_off + kImageDebugDirectorySize > data.size()) break;

        // IMAGE_DEBUG_DIRECTORY.time_date_stamp находится на смещении +4.
        write_u32_le(data, entry_off + 4, 0);

        uint32_t data_type = 0;
        uint32_t pointer_to_raw = 0;
        read_u32_le(data, entry_off + 12, data_type);
        read_u32_le(data, entry_off + 24, pointer_to_raw);

        // IMAGE_DEBUG_TYPE_CODEVIEW = 2; PDB70: "RSDS" | guid[16] | age[4] | name...
        if (data_type == 2 && pointer_to_raw != 0 &&
            static_cast<std::size_t>(pointer_to_raw) + 24 <= data.size()) {
            for (std::size_t b = 4; b < 24; ++b) {
                data[pointer_to_raw + b] = 0;
            }
        }
    }
    return true;
}

BuilderResult<bool> normalize_pe_timestamps_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return BuilderError{BuilderErrorKind::Io, "Failed to open PE file for reading", path};
    }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
    in.close();

    auto norm = normalize_pe_timestamps_in_place(data);
    if (std::holds_alternative<BuilderError>(norm)) {
        return std::get<BuilderError>(norm);
    }

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return BuilderError{BuilderErrorKind::Io, "Failed to open PE file for writing", path};
    }
    out.write(reinterpret_cast<const char*>(data.data()),
              static_cast<std::streamsize>(data.size()));
    if (!out) {
        return BuilderError{BuilderErrorKind::Io, "Failed to write normalized PE file", path};
    }
    return true;
}

// ============================================================
// Stored ZIP для __main__.py (без сжатия, CRC32)
// ============================================================

namespace {

uint32_t crc32_compute(std::string_view data) {
    static const std::array<uint32_t, 256> table = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char ch : data) {
        crc = table[(crc ^ ch) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

} // namespace

std::vector<uint8_t> build_stored_zip_main_py(std::string_view script_content) {
    constexpr std::string_view entry_name = "__main__.py";
    uint32_t crc = crc32_compute(script_content);
    uint32_t sz = static_cast<uint32_t>(script_content.size());

    std::vector<uint8_t> zip;
    zip.reserve(30 + entry_name.size() + sz + 46 + entry_name.size());

    // Local file header.
    push_u32_le(zip, 0x04034B50u);       // signature
    push_u16_le(zip, 20);                // version needed
    push_u16_le(zip, 0);                 // flags
    push_u16_le(zip, 0);                 // compression method 0 = stored
    push_u16_le(zip, 0);                 // mod time
    push_u16_le(zip, 0);                 // mod date
    push_u32_le(zip, crc);
    push_u32_le(zip, sz);                // compressed size
    push_u32_le(zip, sz);                // uncompressed size
    push_u16_le(zip, static_cast<uint16_t>(entry_name.size()));
    push_u16_le(zip, 0);                 // extra len
    zip.insert(zip.end(), entry_name.begin(), entry_name.end());
    zip.insert(zip.end(), script_content.begin(), script_content.end());

    uint32_t cd_offset = static_cast<uint32_t>(zip.size());

    // Central directory header.
    push_u32_le(zip, 0x02014B50u);       // signature
    push_u16_le(zip, 20);                // version made by
    push_u16_le(zip, 20);                // version needed
    push_u16_le(zip, 0);                 // flags
    push_u16_le(zip, 0);                 // compression method
    push_u16_le(zip, 0);                 // mod time
    push_u16_le(zip, 0);                 // mod date
    push_u32_le(zip, crc);
    push_u32_le(zip, sz);
    push_u32_le(zip, sz);
    push_u16_le(zip, static_cast<uint16_t>(entry_name.size()));
    push_u16_le(zip, 0);                 // extra len
    push_u16_le(zip, 0);                 // comment len
    push_u16_le(zip, 0);                 // disk number start
    push_u16_le(zip, 0);                 // internal attrs
    push_u32_le(zip, 0);                 // external attrs
    push_u32_le(zip, 0);                 // local header offset
    zip.insert(zip.end(), entry_name.begin(), entry_name.end());

    uint32_t cd_size = static_cast<uint32_t>(zip.size()) - cd_offset;

    // End of central directory record.
    push_u32_le(zip, 0x06054B50u);
    push_u16_le(zip, 0);                 // disk number
    push_u16_le(zip, 0);                 // disk with cd
    push_u16_le(zip, 1);                 // entries on disk
    push_u16_le(zip, 1);                 // total entries
    push_u32_le(zip, cd_size);
    push_u32_le(zip, cd_offset);
    push_u16_le(zip, 0);                 // comment len

    return zip;
}

// ============================================================
// Launcher
// ============================================================

std::optional<Launcher> Launcher::try_from_path(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
    if (data.empty()) {
        return std::nullopt;
    }

    // 1. Пытаемся прочитать PE-ресурсы RT_RCDATA (как в апстрим Windows-лаунчерах).
    auto kind_res = read_pe_resource(data, yv::trampoline::RESOURCE_TRAMPOLINE_KIND);
    if (kind_res.has_value()) {
        if (kind_res->empty()) {
            throw BuilderError{BuilderErrorKind::UnprocessableMetadata,
                               "Cannot process launcher metadata from resource", path};
        }
        uint32_t code = static_cast<uint8_t>((*kind_res)[0]);
        auto kind_opt = launcher_kind_from_code(code);
        if (!kind_opt.has_value()) {
            throw BuilderError{BuilderErrorKind::UnprocessableMetadata,
                               "Cannot process launcher metadata from resource", path};
        }
        auto path_res = read_pe_resource(data, yv::trampoline::RESOURCE_PYTHON_PATH);
        if (!path_res.has_value()) {
            return std::nullopt;
        }
        Launcher launcher;
        launcher.kind = *kind_opt;
        launcher.python_path = fs::path(*path_res);
        auto script_res = read_pe_resource(data, yv::trampoline::RESOURCE_SCRIPT_DATA);
        if (script_res.has_value()) {
            launcher.script_data.emplace(script_res->begin(), script_res->end());
        }
        return launcher;
    }

    // 2. Запасной путь: разбор хвостового "UVTR" trailer'а.
    auto trailer = yv::trampoline::parse_trailer(data);
    if (trailer.has_value()) {
        Launcher launcher;
        launcher.kind = (trailer->kind == yv::trampoline::TrampolineKind::Script)
                            ? LauncherKind::Script
                            : LauncherKind::Python;
        launcher.python_path = fs::path(trailer->python_path);
        return launcher;
    }

    return std::nullopt;
}

BuilderResult<Launcher> Launcher::read_from_file(const fs::path& path) {
    std::ifstream check(path, std::ios::binary);
    if (!check) {
        return BuilderError{BuilderErrorKind::Io, "Failed to open launcher file", path};
    }
    check.close();
    try {
        auto res = try_from_path(path);
        if (!res.has_value()) {
            return BuilderError{BuilderErrorKind::UnprocessableMetadata,
                                "File is not a valid trampoline launcher", path};
        }
        return *res;
    } catch (const BuilderError& err) {
        return err;
    }
}

BuilderResult<std::vector<uint8_t>> Launcher::to_bytes(bool is_gui) const {
    std::string python_path_str = yv::fs_util::simplified_display(python_path);
    std::vector<uint8_t> base_pe = build_base_pe_image({});

    std::vector<std::pair<std::string, std::string>> resources;
    uint32_t code = launcher_kind_to_code(kind);
    std::string kind_byte(1, static_cast<char>(code));
    resources.emplace_back(yv::trampoline::RESOURCE_TRAMPOLINE_KIND, kind_byte);
    resources.emplace_back(yv::trampoline::RESOURCE_PYTHON_PATH, python_path_str);
    if (script_data.has_value()) {
        resources.emplace_back(
            yv::trampoline::RESOURCE_SCRIPT_DATA,
            std::string(reinterpret_cast<const char*>(script_data->data()), script_data->size()));
    }

    auto pe_res = write_pe_resources(base_pe, resources);
    if (std::holds_alternative<BuilderError>(pe_res)) {
        return pe_res;
    }
    std::vector<uint8_t> out = std::get<std::vector<uint8_t>>(std::move(pe_res));

    // Дописываем хвостовой UVTR trailer (для кроссплатформенного разбора и совместимости).
    yv::trampoline::TrampolineKind tkind =
        (code == 1) ? yv::trampoline::TrampolineKind::Script
                    : yv::trampoline::TrampolineKind::Python;
    yv::trampoline::append_trailer(out, tkind, python_path_str);

    // Настраиваем подсистему PE под GUI (2) или Console (3) в Optional Header.
    if (out.size() > 0x40 + 24 + 68) {
        uint32_t pe_off = 0;
        read_u32_le(out, 0x3C, pe_off);
        std::size_t subsys_off = static_cast<std::size_t>(pe_off) + 24 + 68;
        write_u16_le(out, subsys_off, is_gui ? 2u : 3u);
    }

    (void)normalize_pe_timestamps_in_place(out);
    return out;
}

BuilderResult<bool> Launcher::write_to_file(const fs::path& file_path, bool is_gui) const {
    auto bytes_res = to_bytes(is_gui);
    if (std::holds_alternative<BuilderError>(bytes_res)) {
        return std::get<BuilderError>(bytes_res);
    }
    const auto& bytes = std::get<std::vector<uint8_t>>(bytes_res);

    std::ofstream out(file_path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return BuilderError{BuilderErrorKind::Io, "Failed to create launcher file", file_path};
    }
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    if (!out) {
        return BuilderError{BuilderErrorKind::Io, "Failed to write launcher file", file_path};
    }
    return true;
}

// ============================================================
// Фабричные функции Windows-лаунчеров
// ============================================================

BuilderResult<std::vector<uint8_t>> windows_script_launcher(
    std::string_view launcher_python_script,
    bool is_gui,
    const fs::path& python_executable) {
    // Упаковываем скрипт в ZIP-архив (Stored) как __main__.py.
    std::vector<uint8_t> payload = build_stored_zip_main_py(launcher_python_script);

    Launcher launcher;
    launcher.kind = is_gui ? LauncherKind::GuiScript : LauncherKind::ConsoleScript;
    launcher.python_path = python_executable;
    launcher.script_data = std::move(payload);

    return launcher.to_bytes(is_gui);
}

BuilderResult<std::vector<uint8_t>> windows_python_launcher(
    const fs::path& python_executable,
    WindowMode window_mode) {
    bool is_gui = (window_mode == WindowMode::Windowed);
    Launcher launcher;
    launcher.kind = LauncherKind::Python;
    launcher.python_path = python_executable;
    launcher.script_data = std::nullopt;
    return launcher.to_bytes(is_gui);
}

BuilderResult<std::vector<uint8_t>> windows_gui_launcher(
    const fs::path& python_executable) {
    return windows_python_launcher(python_executable, WindowMode::Windowed);
}

BuilderResult<std::vector<uint8_t>> windows_console_launcher(
    const fs::path& python_executable) {
    return windows_python_launcher(python_executable, WindowMode::Console);
}

// ============================================================
// Обратная совместимость
// ============================================================

bool build_launcher(const fs::path& output, const std::string& python_path) {
    Launcher launcher;
    launcher.kind = LauncherKind::Python;
    launcher.python_path = fs::path(python_path);
    auto res = launcher.write_to_file(output, false);
    return std::holds_alternative<bool>(res) && std::get<bool>(res);
}

} // namespace yv::trampoline_builder
