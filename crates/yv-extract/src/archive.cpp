#include "yv/extract.hpp"
#include "yv/fs.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include <zlib.h>

#ifdef YV_HAS_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

namespace yv::extract {

namespace {

std::string to_lower_str(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

/// Удалить первые `n` компонентов из относительного пути.
std::optional<fs::path> strip_path_components(const fs::path& rel, std::size_t n) {
    if (n == 0) return rel;
    auto it = rel.begin();
    std::size_t skipped = 0;
    while (it != rel.end() && skipped < n) {
        ++it;
        ++skipped;
    }
    if (it == rel.end()) {
        return std::nullopt;
    }
    fs::path out;
    for (; it != rel.end(); ++it) {
        out /= *it;
    }
    if (out.empty()) return std::nullopt;
    return out;
}

/// Вычислить верхнеуровневый каталог, если в `dest` ровно один подкаталог/элемент-каталог.
std::optional<fs::path> detect_top_level_dir(const fs::path& dest) {
    std::error_code ec;
    if (!fs::exists(dest, ec) || !fs::is_directory(dest, ec)) return std::nullopt;
    std::vector<fs::path> top;
    for (const auto& entry : fs::directory_iterator(dest, ec)) {
        if (ec) break;
        top.push_back(entry.path());
    }
    if (top.size() == 1) {
        std::error_code ec2;
        if (fs::is_directory(top[0], ec2)) {
            return top[0];
        }
    }
    return std::nullopt;
}

bool path_is_within_dest(const fs::path& dest_canonical, const fs::path& rel_path) {
    std::error_code ec;
    auto full = fs::weakly_canonical(dest_canonical / rel_path, ec);
    if (ec) return false;
    auto dest_str = dest_canonical.generic_string();
    auto full_str = full.generic_string();
    if (full_str == dest_str) return true;
    if (full_str.size() > dest_str.size() &&
        full_str.compare(0, dest_str.size(), dest_str) == 0 &&
        full_str[dest_str.size()] == '/') {
        return true;
    }
    return false;
}

} // namespace

// ============================================================================
// Определение формата архива
// ============================================================================

std::string_view archive_format_name(ArchiveFormat fmt) {
    switch (fmt) {
        case ArchiveFormat::Zip: return "zip";
        case ArchiveFormat::TarGz: return "tar.gz";
        case ArchiveFormat::TarBz2: return "tar.bz2";
        case ArchiveFormat::TarXz: return "tar.xz";
        case ArchiveFormat::TarZst: return "tar.zst";
        case ArchiveFormat::Tar: return "tar";
        case ArchiveFormat::TarLzma: return "tar.lzma";
    }
    return "tar";
}

std::optional<ArchiveFormat> detect_from_extension(const fs::path& path) {
    std::string name = to_lower_str(path.filename().string());
    if (name.ends_with(".zip")) return ArchiveFormat::Zip;
    if (name.ends_with(".tar.gz") || name.ends_with(".tgz")) return ArchiveFormat::TarGz;
    if (name.ends_with(".tar.bz2") || name.ends_with(".tbz") || name.ends_with(".tbz2")) {
        return ArchiveFormat::TarBz2;
    }
    if (name.ends_with(".tar.xz") || name.ends_with(".txz")) return ArchiveFormat::TarXz;
    if (name.ends_with(".tar.zst")) return ArchiveFormat::TarZst;
    if (name.ends_with(".tar.lzma") || name.ends_with(".tlz")) return ArchiveFormat::TarLzma;
    if (name.ends_with(".tar")) return ArchiveFormat::Tar;

    // Проверка через upstream SourceDistExtension как дополнительная валидация
    auto ext_res = yv::filename::parse_source_dist_extension(path);
    if (std::holds_alternative<yv::filename::SourceDistExtension>(ext_res)) {
        switch (std::get<yv::filename::SourceDistExtension>(ext_res)) {
            case yv::filename::SourceDistExtension::Zip: return ArchiveFormat::Zip;
            case yv::filename::SourceDistExtension::TarGz:
            case yv::filename::SourceDistExtension::Tgz: return ArchiveFormat::TarGz;
            case yv::filename::SourceDistExtension::TarBz2:
            case yv::filename::SourceDistExtension::Tbz: return ArchiveFormat::TarBz2;
            case yv::filename::SourceDistExtension::TarXz:
            case yv::filename::SourceDistExtension::Txz: return ArchiveFormat::TarXz;
            case yv::filename::SourceDistExtension::TarZst: return ArchiveFormat::TarZst;
            case yv::filename::SourceDistExtension::TarLzma:
            case yv::filename::SourceDistExtension::Tlz: return ArchiveFormat::TarLzma;
            case yv::filename::SourceDistExtension::TarLz:
            case yv::filename::SourceDistExtension::Tar: return ArchiveFormat::Tar;
        }
    }
    return std::nullopt;
}

std::optional<ArchiveFormat> detect_from_magic(const uint8_t* data, std::size_t len) {
    if (!data || len == 0) return std::nullopt;
    // ZIP: local file header (PK\x03\x04), empty archive (PK\x05\x06), spanned (PK\x07\x08)
    if (len >= 4 && data[0] == 'P' && data[1] == 'K' &&
        ((data[2] == 0x03 && data[3] == 0x04) ||
         (data[2] == 0x05 && data[3] == 0x06) ||
         (data[2] == 0x07 && data[3] == 0x08))) {
        return ArchiveFormat::Zip;
    }
    // GZIP
    if (len >= 2 && data[0] == 0x1f && data[1] == 0x8b) {
        return ArchiveFormat::TarGz;
    }
    // BZIP2
    if (len >= 3 && data[0] == 'B' && data[1] == 'Z' && data[2] == 'h') {
        return ArchiveFormat::TarBz2;
    }
    // XZ
    if (len >= 6 && data[0] == 0xfd && data[1] == '7' && data[2] == 'z' &&
        data[3] == 'X' && data[4] == 'Z' && data[5] == 0x00) {
        return ArchiveFormat::TarXz;
    }
    // ZSTD
    if (len >= 4 && data[0] == 0x28 && data[1] == 0xb5 && data[2] == 0x2f && data[3] == 0xfd) {
        return ArchiveFormat::TarZst;
    }
    // LZMA alone
    if (len >= 3 && data[0] == 0x5d && data[1] == 0x00 && data[2] == 0x00) {
        return ArchiveFormat::TarLzma;
    }
    // POSIX ustar в заголовке TAR со смещения 257
    if (len >= 262 && std::memcmp(data + 257, "ustar", 5) == 0) {
        return ArchiveFormat::Tar;
    }
    return std::nullopt;
}

std::optional<ArchiveFormat> detect_format(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (in) {
        std::array<uint8_t, 512> buf{};
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        std::streamsize n = in.gcount();
        if (n > 0) {
            if (auto magic = detect_from_magic(buf.data(), static_cast<std::size_t>(n))) {
                return magic;
            }
        }
    }
    return detect_from_extension(path);
}

ArchiveFormat detect(const std::string& path) {
    if (auto fmt = detect_from_extension(fs::path(path))) {
        return *fmt;
    }
    return ArchiveFormat::Tar;
}

// ============================================================================
// Вспомогательные функции записи файлов при извлечении
// ============================================================================

namespace {

#ifdef YV_HAS_LIBARCHIVE

struct LibArchiveDeleter {
    void operator()(struct archive* a) const {
        if (a) {
            archive_read_close(a);
            archive_read_free(a);
        }
    }
};

struct LibArchiveEntryDeleter {
    void operator()(struct archive_entry* e) const {
        if (e) archive_entry_free(e);
    }
};

/// Открыть архив на чтение через libarchive.
std::unique_ptr<struct archive, LibArchiveDeleter> open_libarchive(
    const fs::path& archive_path, ArchiveFormat fmt) {
    std::unique_ptr<struct archive, LibArchiveDeleter> a(archive_read_new());
    if (!a) {
        throw ExtractError(ExtractError::Kind::Io, "Failed to allocate libarchive reader");
    }
    if (fmt == ArchiveFormat::Zip) {
        archive_read_support_format_zip(a.get());
    } else {
        archive_read_support_filter_all(a.get());
        archive_read_support_format_tar(a.get());
    }
    if (archive_read_open_filename(a.get(), archive_path.c_str(), 65536) != ARCHIVE_OK) {
        std::string err = archive_error_string(a.get()) ? archive_error_string(a.get()) : "unknown error";
        throw ExtractError(ExtractError::Kind::InvalidArchive,
                           "Failed to open archive `" + archive_path.string() + "`: " + err);
    }
    return a;
}

/// Потоково прочитать текущую запись libarchive в буфер (для read_file_from_archive).
std::string read_current_libarchive_entry(struct archive* a) {
    std::string out;
    std::array<char, 65536> buf{};
    while (true) {
        la_ssize_t n = archive_read_data(a, buf.data(), buf.size());
        if (n < 0) {
            std::string err = archive_error_string(a) ? archive_error_string(a) : "read error";
            throw ExtractError(ExtractError::Kind::InvalidArchive,
                               "Failed to read archive entry: " + err);
        }
        if (n == 0) break;
        out.append(buf.data(), static_cast<std::size_t>(n));
    }
    return out;
}

void extract_with_libarchive(const fs::path& archive_path,
                             const fs::path& dest,
                             ArchiveFormat fmt,
                             const ExtractOptions& options,
                             ExtractResult& result) {
    std::error_code ec;
    fs::create_directories(dest, ec);
    if (ec) {
        throw ExtractError(ExtractError::Kind::Io,
                           "Failed to create extraction directory `" + dest.string() + "`: " + ec.message());
    }
    auto dest_canonical = fs::weakly_canonical(dest, ec);
    if (ec) dest_canonical = fs::absolute(dest, ec);

    auto a = open_libarchive(archive_path, fmt);
    struct archive_entry* entry = nullptr;

    // Если вычисляются хеши, инициализируем дерево dirhash
    if (options.compute_hashes) {
        result.dirhash_tree.emplace();
    }

    while (true) {
        int r = archive_read_next_header(a.get(), &entry);
        if (r == ARCHIVE_EOF) break;
        if (r != ARCHIVE_OK && r != ARCHIVE_WARN) {
            std::string err = archive_error_string(a.get()) ? archive_error_string(a.get()) : "corrupt archive";
            throw ExtractError(ExtractError::Kind::InvalidArchive,
                               "Invalid archive `" + archive_path.string() + "`: " + err);
        }

        const char* raw_name = archive_entry_pathname(entry);
        if (!raw_name) {
            if (options.validate_paths) {
                throw ExtractError(ExtractError::Kind::EmptyFilename,
                                   "Archive contains a file with an empty filename");
            }
            continue;
        }

        std::string raw_name_str(raw_name);
        auto sanitized_opt = SanitizedArchivePath::from_archive_member(raw_name_str);
        if (!sanitized_opt.has_value()) {
            if (options.validate_paths) {
                throw ExtractError(ExtractError::Kind::UnsafePath,
                                   "Archive contains unsafe path: `" + raw_name_str + "`",
                                   raw_name_str);
            }
            continue;
        }

        fs::path rel_path = sanitized_opt->path();
        if (options.strip_components > 0) {
            auto stripped = strip_path_components(rel_path, options.strip_components);
            if (!stripped.has_value()) {
                continue;
            }
            rel_path = *stripped;
        }

        fs::path full_path = dest / rel_path;
        // Дополнительная защита: полный путь обязан находиться внутри dest
        if (options.validate_paths && !path_is_within_dest(dest_canonical, rel_path)) {
            throw ExtractError(ExtractError::Kind::UnsafePath,
                               "Archive entry escapes extraction root: `" + raw_name_str + "`",
                               raw_name_str);
        }

        mode_t filetype = archive_entry_filetype(entry);
        bool is_dir = (filetype == AE_IFDIR) ||
                      (!raw_name_str.empty() && raw_name_str.back() == '/');

        if (is_dir) {
            fs::create_directories(full_path, ec);
            if (ec) {
                throw ExtractError(ExtractError::Kind::Io,
                                   "Failed to create directory `" + full_path.string() + "`: " + ec.message());
            }
            if (options.compute_hashes && result.dirhash_tree) {
                result.dirhash_tree->add_empty_dir(rel_path.generic_string());
            }
            if (options.preserve_permissions) {
                mode_t perm = archive_entry_perm(entry);
                if (perm != 0) {
                    fs::permissions(full_path, static_cast<fs::perms>(perm),
                                    fs::perm_options::replace, ec);
                }
            }
            continue;
        }

        // Обработка симлинков и жестких ссылок
        const char* symlink_target = archive_entry_symlink(entry);
        if (symlink_target && symlink_target[0] != '\0') {
            std::string target(symlink_target);
            if (options.validate_paths) {
                if (!is_symlink_target_safe(rel_path, target, dest)) {
                    throw ExtractError(ExtractError::Kind::SymlinkEscape,
                                       "Archive symlink `" + rel_path.generic_string() +
                                       "` escapes extraction root via target `" + target + "`",
                                       rel_path.generic_string());
                }
            } else if (!is_symlink_target_safe(rel_path, target, dest)) {
                continue;
            }
            fs::create_directories(full_path.parent_path(), ec);
            fs::remove(full_path, ec);
            fs::create_symlink(target, full_path, ec);
            if (ec) {
                throw ExtractError(ExtractError::Kind::Io,
                                   "Failed to create symlink `" + full_path.string() + "`: " + ec.message());
            }
            continue;
        }

        const char* hardlink_target = archive_entry_hardlink(entry);
        if (hardlink_target && hardlink_target[0] != '\0') {
            std::string target(hardlink_target);
            auto sanitized_target = SanitizedArchivePath::from_archive_member(target);
            if (!sanitized_target.has_value()) {
                if (options.validate_paths) {
                    throw ExtractError(ExtractError::Kind::SymlinkEscape,
                                       "Archive hardlink `" + rel_path.generic_string() +
                                       "` escapes extraction root via target `" + target + "`",
                                       rel_path.generic_string());
                }
                continue;
            }
            fs::create_directories(full_path.parent_path(), ec);
            fs::path target_full = dest / sanitized_target->path();
            if (fs::exists(target_full, ec)) {
                fs::remove(full_path, ec);
                auto target_canon = fs::weakly_canonical(target_full, ec);
                if (options.validate_paths && !path_is_within_dest(dest_canonical, sanitized_target->path())) {
                    throw ExtractError(ExtractError::Kind::SymlinkEscape,
                                       "Archive hardlink escapes extraction root",
                                       rel_path.generic_string());
                }
                fs::create_hard_link(target_canon, full_path, ec);
                if (ec) {
                    fs::copy_file(target_canon, full_path, fs::copy_options::overwrite_existing, ec);
                }
            }
            continue;
        }

        // Обычный файл
        if (fs::exists(full_path, ec) && fs::is_symlink(full_path, ec)) {
            // Не записываем сквозь существующий симлинк
            throw ExtractError(ExtractError::Kind::UnsafePath,
                               "Refusing to overwrite symlink at `" + full_path.string() + "`",
                               rel_path.generic_string());
        }
        if (!full_path.parent_path().empty()) {
            fs::create_directories(full_path.parent_path(), ec);
            if (ec) {
                throw ExtractError(ExtractError::Kind::Io,
                                   "Failed to create parent directory `" + full_path.parent_path().string() + "`: " + ec.message());
            }
        }

        std::ofstream out(full_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw ExtractError(ExtractError::Kind::Io,
                               "Failed to open output file `" + full_path.string() + "`");
        }

        std::optional<Blake3StreamingHasher> file_hasher;
        if (options.compute_hashes) {
            file_hasher.emplace();
        }

        uint64_t file_bytes = 0;
        const void* buff = nullptr;
        size_t size = 0;
        la_int64_t offset = 0;
        while (true) {
            int dr = archive_read_data_block(a.get(), &buff, &size, &offset);
            if (dr == ARCHIVE_EOF) break;
            if (dr != ARCHIVE_OK) {
                std::string err = archive_error_string(a.get()) ? archive_error_string(a.get()) : "read error";
                throw ExtractError(ExtractError::Kind::InvalidArchive,
                                   "Failed to read data for `" + rel_path.generic_string() + "`: " + err);
            }
            if (size > 0) {
                out.write(static_cast<const char*>(buff), static_cast<std::streamsize>(size));
                if (!out) {
                    throw ExtractError(ExtractError::Kind::Io,
                                       "Failed to write extracted file `" + full_path.string() + "`");
                }
                file_bytes += size;
                if (file_hasher) {
                    file_hasher->update(buff, size);
                }
            }
        }
        out.close();

        // Права доступа (Unix-режим из заголовка)
        mode_t perm = archive_entry_perm(entry);
        if (options.preserve_permissions && perm != 0) {
            fs::permissions(full_path, static_cast<fs::perms>(perm),
                            fs::perm_options::replace, ec);
        } else if (perm & 0x49) {  // 0o111 любой бит исполнения — сохраняем
            fs::permissions(full_path, fs::perms::owner_all | fs::perms::group_read |
                                       fs::perms::group_exec | fs::perms::others_read |
                                       fs::perms::others_exec,
                            fs::perm_options::add, ec);
        }

        result.total_bytes += file_bytes;
        result.extracted_files.push_back(full_path);

        if (file_hasher && result.dirhash_tree) {
            Blake3Hash h = file_hasher->finalize();
            result.dirhash_tree->add_file(rel_path.generic_string(), h);
        }
    }

    if (options.compute_hashes) {
        result.sha256_hex = sha256_file_hex(archive_path);
    }
    result.top_level_dir = detect_top_level_dir(dest);
}

#else // !YV_HAS_LIBARCHIVE — запасная реализация через zlib (ZIP и несжатый TAR)

uint32_t read_u16_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8);
}

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

void extract_zip_zlib_fallback(const fs::path& archive_path,
                               const fs::path& dest,
                               const ExtractOptions& options,
                               ExtractResult& result) {
    std::error_code ec;
    fs::create_directories(dest, ec);
    auto dest_canonical = fs::weakly_canonical(dest, ec);
    if (ec) dest_canonical = fs::absolute(dest, ec);

    std::ifstream in(archive_path, std::ios::binary);
    if (!in) {
        throw ExtractError(ExtractError::Kind::Io,
                           "Failed to open ZIP archive `" + archive_path.string() + "`");
    }

    if (options.compute_hashes) {
        result.dirhash_tree.emplace();
    }

    while (true) {
        uint8_t sig_buf[4]{};
        in.read(reinterpret_cast<char*>(sig_buf), 4);
        if (in.gcount() < 4) break;
        uint32_t sig = read_u32_le(sig_buf);
        if (sig == 0x02014b50u || sig == 0x06054b50u) {
            break;  // central directory / EOCD
        }
        if (sig != 0x04034b50u) {
            throw ExtractError(ExtractError::Kind::InvalidArchive,
                               "Invalid ZIP local file header signature");
        }
        uint8_t hdr[26]{};
        in.read(reinterpret_cast<char*>(hdr), 26);
        if (in.gcount() < 26) {
            throw ExtractError(ExtractError::Kind::InvalidArchive,
                               "Truncated ZIP local file header");
        }
        uint16_t flags = static_cast<uint16_t>(read_u16_le(hdr + 2));
        uint16_t method = static_cast<uint16_t>(read_u16_le(hdr + 4));
        uint32_t expected_crc = read_u32_le(hdr + 10);
        uint32_t comp_size = read_u32_le(hdr + 14);
        uint32_t uncomp_size = read_u32_le(hdr + 18);
        uint16_t name_len = static_cast<uint16_t>(read_u16_le(hdr + 22));
        uint16_t extra_len = static_cast<uint16_t>(read_u16_le(hdr + 24));

        std::string name(name_len, '\0');
        in.read(name.data(), name_len);
        in.seekg(extra_len, std::ios::cur);

        auto sanitized_opt = SanitizedArchivePath::from_archive_member(name);
        if (!sanitized_opt.has_value()) {
            if (options.validate_paths) {
                throw ExtractError(ExtractError::Kind::UnsafePath,
                                   "Archive contains unsafe path: `" + name + "`", name);
            }
            in.seekg(comp_size, std::ios::cur);
            continue;
        }
        fs::path rel_path = sanitized_opt->path();
        if (options.strip_components > 0) {
            auto stripped = strip_path_components(rel_path, options.strip_components);
            if (!stripped.has_value()) {
                in.seekg(comp_size, std::ios::cur);
                continue;
            }
            rel_path = *stripped;
        }

        std::string comp_data(comp_size, '\0');
        if (comp_size > 0) {
            in.read(comp_data.data(), comp_size);
            if (static_cast<uint32_t>(in.gcount()) < comp_size) {
                throw ExtractError(ExtractError::Kind::InvalidArchive, "Truncated ZIP entry data");
            }
        }

        // Обработка data descriptor после данных, если установлен бит 3 флагов
        if (flags & 0x0008u) {
            uint8_t dd_sig[4]{};
            in.read(reinterpret_cast<char*>(dd_sig), 4);
            if (in.gcount() == 4 && read_u32_le(dd_sig) == 0x08074b50u) {
                in.seekg(12, std::ios::cur);
            } else {
                in.seekg(8, std::ios::cur);
            }
        }

        bool is_dir = (!name.empty() && name.back() == '/');
        fs::path full_path = dest / rel_path;
        if (is_dir) {
            fs::create_directories(full_path, ec);
            if (options.compute_hashes && result.dirhash_tree) {
                result.dirhash_tree->add_empty_dir(rel_path.generic_string());
            }
            continue;
        }
        if (options.validate_paths && !path_is_within_dest(dest_canonical, rel_path)) {
            throw ExtractError(ExtractError::Kind::UnsafePath,
                               "Archive entry escapes extraction root: `" + name + "`", name);
        }

        std::string data;
        if (method == 0) {
            data = std::move(comp_data);
        } else if (method == 8) {
            data.resize(uncomp_size);
            z_stream zs{};
            zs.next_in = reinterpret_cast<Bytef*>(comp_data.data());
            zs.avail_in = static_cast<uInt>(comp_data.size());
            zs.next_out = reinterpret_cast<Bytef*>(data.data());
            zs.avail_out = static_cast<uInt>(data.size());
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
                throw ExtractError(ExtractError::Kind::InvalidArchive, "zlib inflateInit2 failed");
            }
            int zr = inflate(&zs, Z_FINISH);
            inflateEnd(&zs);
            if (zr != Z_STREAM_END && zr != Z_OK && zr != Z_BUF_ERROR) {
                throw ExtractError(ExtractError::Kind::InvalidArchive, "zlib inflate failed");
            }
            data.resize(zs.total_out);
        } else {
            throw ExtractError(ExtractError::Kind::UnsupportedCompression,
                               "Archive contains a file with an unsupported compression method");
        }

        uint32_t actual_crc = static_cast<uint32_t>(
            crc32(0L, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
        if (!(flags & 0x0008u) && actual_crc != expected_crc) {
            if (!insecure_no_validate()) {
                throw ExtractError(ExtractError::Kind::BadCrc32,
                                   "Bad CRC for file: " + rel_path.generic_string(),
                                   rel_path.generic_string(), actual_crc, expected_crc);
            }
        }

        fs::create_directories(full_path.parent_path(), ec);
        std::ofstream out(full_path, std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.close();

        result.total_bytes += data.size();
        result.extracted_files.push_back(full_path);
        if (options.compute_hashes && result.dirhash_tree) {
            result.dirhash_tree->add_file(rel_path.generic_string(), blake3_hash(data));
        }
    }

    if (options.compute_hashes) {
        result.sha256_hex = sha256_file_hex(archive_path);
    }
    result.top_level_dir = detect_top_level_dir(dest);
}

void extract_tar_zlib_fallback(const fs::path& archive_path,
                               const fs::path& dest,
                               ArchiveFormat fmt,
                               const ExtractOptions& options,
                               ExtractResult& result) {
    std::error_code ec;
    fs::create_directories(dest, ec);

    // Без libarchive поддерживаем несжатый TAR и TAR.GZ (через gzopen)
    std::string raw;
    if (fmt == ArchiveFormat::Tar) {
        std::ifstream in(archive_path, std::ios::binary);
        if (!in) {
            throw ExtractError(ExtractError::Kind::Io,
                               "Failed to open TAR archive `" + archive_path.string() + "`");
        }
        raw.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    } else if (fmt == ArchiveFormat::TarGz) {
        gzFile gz = gzopen(archive_path.c_str(), "rb");
        if (!gz) {
            throw ExtractError(ExtractError::Kind::Io,
                               "Failed to open gzip archive `" + archive_path.string() + "`");
        }
        std::array<char, 65536> buf{};
        int n = 0;
        while ((n = gzread(gz, buf.data(), static_cast<unsigned int>(buf.size()))) > 0) {
            raw.append(buf.data(), static_cast<std::size_t>(n));
        }
        gzclose(gz);
    } else {
        throw ExtractError(ExtractError::Kind::UnsupportedCompression,
                           "Archive format requires libarchive for decompression");
    }

    if (options.compute_hashes) {
        result.dirhash_tree.emplace();
    }

    std::size_t pos = 0;
    while (pos + 512 <= raw.size()) {
        const uint8_t* hdr = reinterpret_cast<const uint8_t*>(raw.data() + pos);
        bool all_zero = true;
        for (int i = 0; i < 512; ++i) {
            if (hdr[i] != 0) { all_zero = false; break; }
        }
        if (all_zero) break;

        std::string name(hdr, strnlen(reinterpret_cast<const char*>(hdr), 100));
        std::string prefix(hdr + 345, strnlen(reinterpret_cast<const char*>(hdr + 345), 155));
        if (!prefix.empty()) {
            name = prefix + "/" + name;
        }
        uint64_t size = std::strtoull(std::string(reinterpret_cast<const char*>(hdr + 124), 12).c_str(), nullptr, 8);
        char typeflag = static_cast<char>(hdr[156]);
        mode_t mode = static_cast<mode_t>(std::strtoul(std::string(reinterpret_cast<const char*>(hdr + 100), 8).c_str(), nullptr, 8));
        pos += 512;

        std::string_view data;
        if (pos + size <= raw.size()) {
            data = std::string_view(raw.data() + pos, static_cast<std::size_t>(size));
            pos += static_cast<std::size_t>((size + 511) / 512 * 512);
        }

        auto sanitized_opt = SanitizedArchivePath::from_archive_member(name);
        if (!sanitized_opt.has_value()) {
            if (options.validate_paths) {
                throw ExtractError(ExtractError::Kind::UnsafePath,
                                   "Archive contains unsafe path: `" + name + "`", name);
            }
            continue;
        }
        fs::path rel_path = sanitized_opt->path();
        if (options.strip_components > 0) {
            auto stripped = strip_path_components(rel_path, options.strip_components);
            if (!stripped.has_value()) continue;
            rel_path = *stripped;
        }
        fs::path full_path = dest / rel_path;

        if (typeflag == '5' || (!name.empty() && name.back() == '/')) {
            fs::create_directories(full_path, ec);
            if (options.compute_hashes && result.dirhash_tree) {
                result.dirhash_tree->add_empty_dir(rel_path.generic_string());
            }
            continue;
        }
        if (typeflag == '2') {
            std::string target(reinterpret_cast<const char*>(hdr + 157), strnlen(reinterpret_cast<const char*>(hdr + 157), 100));
            if (options.validate_paths && !is_symlink_target_safe(rel_path, target, dest)) {
                throw ExtractError(ExtractError::Kind::SymlinkEscape,
                                   "Archive symlink escapes extraction root", rel_path.generic_string());
            }
            fs::create_directories(full_path.parent_path(), ec);
            fs::remove(full_path, ec);
            fs::create_symlink(target, full_path, ec);
            continue;
        }

        fs::create_directories(full_path.parent_path(), ec);
        std::ofstream out(full_path, std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.close();
        if (options.preserve_permissions && (mode & 0x1ff) != 0) {
            fs::permissions(full_path, static_cast<fs::perms>(mode & 0x1ff), fs::perm_options::replace, ec);
        }
        result.total_bytes += data.size();
        result.extracted_files.push_back(full_path);
        if (options.compute_hashes && result.dirhash_tree) {
            result.dirhash_tree->add_file(rel_path.generic_string(), blake3_hash(data));
        }
    }

    if (options.compute_hashes) {
        result.sha256_hex = sha256_file_hex(archive_path);
    }
    result.top_level_dir = detect_top_level_dir(dest);
}

#endif // YV_HAS_LIBARCHIVE

} // namespace

// ============================================================================
// Публичные функции извлечения
// ============================================================================

ExtractResult extract_archive_with_options(const fs::path& archive,
                                           const fs::path& dest,
                                           ArchiveFormat fmt,
                                           const ExtractOptions& options) {
    ExtractResult result;
#ifdef YV_HAS_LIBARCHIVE
    extract_with_libarchive(archive, dest, fmt, options, result);
#else
    if (fmt == ArchiveFormat::Zip) {
        extract_zip_zlib_fallback(archive, dest, options, result);
    } else {
        extract_tar_zlib_fallback(archive, dest, fmt, options, result);
    }
#endif
    return result;
}

ExtractResult extract_archive_with_options(const fs::path& archive,
                                           const fs::path& dest,
                                           const ExtractOptions& options) {
    auto fmt = detect_format(archive);
    if (!fmt.has_value()) {
        throw ExtractError(ExtractError::Kind::ArchiveFormat,
                           "Could not determine archive format for `" + archive.string() + "`");
    }
    return extract_archive_with_options(archive, dest, *fmt, options);
}

ExtractResult extract_zip(const fs::path& archive,
                          const fs::path& dest,
                          const ExtractOptions& options) {
    return extract_archive_with_options(archive, dest, ArchiveFormat::Zip, options);
}

ExtractResult extract_tar(const fs::path& archive,
                          const fs::path& dest,
                          const ExtractOptions& options) {
    auto fmt = detect_format(archive);
    ArchiveFormat target = ArchiveFormat::Tar;
    if (fmt.has_value() && *fmt != ArchiveFormat::Zip) {
        target = *fmt;
    }
    return extract_archive_with_options(archive, dest, target, options);
}

bool extract(const std::string& archive, const std::string& dest, ArchiveFormat fmt) {
    try {
        (void)extract_archive_with_options(fs::path(archive), fs::path(dest), fmt, ExtractOptions{});
        return true;
    } catch (...) {
        return false;
    }
}

bool extract_archive(const std::string& archive, const std::string& dest) {
    return extract(archive, dest, detect(archive));
}

ExtractResult extract_to_temp_and_persist(const fs::path& archive,
                                          const fs::path& cache_builds_dir,
                                          const ExtractOptions& options) {
    std::error_code ec;
    fs::create_directories(cache_builds_dir, ec);
    if (ec) {
        throw ExtractError(ExtractError::Kind::Io,
                           "Failed to create builds directory `" + cache_builds_dir.string() + "`: " + ec.message());
    }

    static std::mt19937_64 rng(
        static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) ^
        reinterpret_cast<uintptr_t>(&cache_builds_dir));
    std::string suffix;
    {
        char buf[33];
        std::snprintf(buf, sizeof(buf), "%016llx%08x",
                      static_cast<unsigned long long>(rng() & 0xffffffffffffffffULL),
                      static_cast<unsigned>(rng() & 0xffffffffULL));
        suffix = buf;
    }

    fs::path staging = cache_builds_dir / (".tmp-" + suffix);
    fs::path final_dir = cache_builds_dir / ("extracted-" + suffix);

    auto res = extract_archive_with_options(archive, staging, options);

    // Атомарно переводим временный каталог в постоянный
    fs::rename(staging, final_dir, ec);
    if (ec) {
        // Откат: пробуем копирование и уборку
        fs::copy(staging, final_dir, fs::copy_options::recursive, ec);
        fs::remove_all(staging, ec);
    }

    // Обновляем пути в результате, чтобы они указывали на постоянный каталог
    for (auto& p : res.extracted_files) {
        auto rel = fs::relative(p, staging, ec);
        if (!ec && !rel.empty()) {
            p = final_dir / rel;
        }
    }
    if (res.top_level_dir.has_value()) {
        auto rel = fs::relative(*res.top_level_dir, staging, ec);
        if (!ec && !rel.empty()) {
            res.top_level_dir = final_dir / rel;
        } else {
            res.top_level_dir = detect_top_level_dir(final_dir);
        }
    } else {
        res.top_level_dir = detect_top_level_dir(final_dir);
    }

    return res;
}

fs::path strip_component(const fs::path& source) {
    std::error_code ec;
    if (!fs::exists(source, ec) || !fs::is_directory(source, ec)) {
        throw ExtractError(ExtractError::Kind::Io,
                           "Failed to read directory: " + source.string());
    }
    std::vector<fs::path> entries;
    for (const auto& entry : fs::directory_iterator(source, ec)) {
        if (ec) {
            throw ExtractError(ExtractError::Kind::Io,
                               "Failed to read directory: " + source.string());
        }
        entries.push_back(entry.path());
    }
    if (entries.empty()) {
        throw ExtractError(ExtractError::Kind::EmptyArchive,
                           "The top-level of the archive must only contain a single directory, but it's empty");
    }
    if (entries.size() > 1) {
        throw ExtractError(ExtractError::Kind::NonSingularArchive,
                           "The top-level of the archive must only contain a single directory");
    }
    return entries[0];
}

std::vector<ArchiveEntryInfo> list_entries(const fs::path& archive) {
    std::vector<ArchiveEntryInfo> entries;
    auto fmt_opt = detect_format(archive);
    if (!fmt_opt.has_value()) {
        return entries;
    }
    ArchiveFormat fmt = *fmt_opt;

#ifdef YV_HAS_LIBARCHIVE
    try {
        auto a = open_libarchive(archive, fmt);
        struct archive_entry* entry = nullptr;
        while (true) {
            int r = archive_read_next_header(a.get(), &entry);
            if (r == ARCHIVE_EOF) break;
            if (r != ARCHIVE_OK && r != ARCHIVE_WARN) break;

            ArchiveEntryInfo info;
            const char* raw_name = archive_entry_pathname(entry);
            if (raw_name) info.path = raw_name;
            info.size = static_cast<uint64_t>(std::max<la_int64_t>(0, archive_entry_size(entry)));
            info.compressed_size = info.size;
            mode_t ft = archive_entry_filetype(entry);
            info.is_dir = (ft == AE_IFDIR) || (!info.path.empty() && info.path.back() == '/');
            info.is_symlink = (ft == AE_IFLNK);
            const char* sym = archive_entry_symlink(entry);
            if (sym) info.symlink_target = std::string(sym);
            entries.push_back(std::move(info));
        }
    } catch (...) {
        return entries;
    }
#else
    // Запасной разбор заголовков ZIP/несжатого TAR
    if (fmt == ArchiveFormat::Zip) {
        std::ifstream in(archive, std::ios::binary);
        while (in) {
            uint8_t hdr[30]{};
            in.read(reinterpret_cast<char*>(hdr), 30);
            if (in.gcount() < 30) break;
            uint32_t sig = read_u32_le(hdr);
            if (sig != 0x04034b50u) break;
            uint16_t flags = static_cast<uint16_t>(read_u16_le(hdr + 6));
            uint32_t crc = read_u32_le(hdr + 14);
            uint32_t comp_size = read_u32_le(hdr + 18);
            uint32_t uncomp_size = read_u32_le(hdr + 22);
            uint16_t name_len = static_cast<uint16_t>(read_u16_le(hdr + 26));
            uint16_t extra_len = static_cast<uint16_t>(read_u16_le(hdr + 28));
            std::string name(name_len, '\0');
            in.read(name.data(), name_len);
            in.seekg(extra_len + comp_size, std::ios::cur);
            if (flags & 0x0008u) {
                uint8_t dd[4]{};
                in.read(reinterpret_cast<char*>(dd), 4);
                if (in.gcount() == 4 && read_u32_le(dd) == 0x08074b50u) {
                    in.seekg(12, std::ios::cur);
                } else {
                    in.seekg(8, std::ios::cur);
                }
            }
            ArchiveEntryInfo info;
            info.path = name;
            info.size = uncomp_size;
            info.compressed_size = comp_size;
            info.is_dir = (!name.empty() && name.back() == '/');
            info.crc32 = crc;
            entries.push_back(std::move(info));
        }
    } else if (fmt == ArchiveFormat::Tar) {
        std::ifstream in(archive, std::ios::binary);
        while (in) {
            uint8_t hdr[512]{};
            in.read(reinterpret_cast<char*>(hdr), 512);
            if (in.gcount() < 512) break;
            bool all_zero = true;
            for (int i = 0; i < 512; ++i) if (hdr[i] != 0) { all_zero = false; break; }
            if (all_zero) break;
            std::string name(hdr, strnlen(reinterpret_cast<const char*>(hdr), 100));
            std::string prefix(hdr + 345, strnlen(reinterpret_cast<const char*>(hdr + 345), 155));
            if (!prefix.empty()) name = prefix + "/" + name;
            uint64_t size = std::strtoull(std::string(reinterpret_cast<const char*>(hdr + 124), 12).c_str(), nullptr, 8);
            char typeflag = static_cast<char>(hdr[156]);
            in.seekg(static_cast<std::streamoff>((size + 511) / 512 * 512), std::ios::cur);
            ArchiveEntryInfo info;
            info.path = name;
            info.size = size;
            info.compressed_size = size;
            info.is_dir = (typeflag == '5') || (!name.empty() && name.back() == '/');
            info.is_symlink = (typeflag == '2');
            if (info.is_symlink) {
                info.symlink_target = std::string(reinterpret_cast<const char*>(hdr + 157),
                                                  strnlen(reinterpret_cast<const char*>(hdr + 157), 100));
            }
            entries.push_back(std::move(info));
        }
    }
#endif

    return entries;
}

std::vector<std::string> list_contents(const std::string& archive) {
    auto entries = list_entries(fs::path(archive));
    std::vector<std::string> result;
    result.reserve(entries.size());
    for (auto& e : entries) {
        result.push_back(std::move(e.path));
    }
    return result;
}

std::optional<std::string> read_file_from_archive(const fs::path& archive,
                                                  std::string_view member_path) {
    auto fmt_opt = detect_format(archive);
    if (!fmt_opt.has_value()) {
        return std::nullopt;
    }
    ArchiveFormat fmt = *fmt_opt;

#ifdef YV_HAS_LIBARCHIVE
    try {
        auto a = open_libarchive(archive, fmt);
        struct archive_entry* entry = nullptr;
        while (true) {
            int r = archive_read_next_header(a.get(), &entry);
            if (r == ARCHIVE_EOF) break;
            if (r != ARCHIVE_OK && r != ARCHIVE_WARN) break;
            const char* raw_name = archive_entry_pathname(entry);
            if (!raw_name) continue;
            std::string_view sv(raw_name);
            if (sv == member_path) {
                return read_current_libarchive_entry(a.get());
            }
            auto sanitized = SanitizedArchivePath::from_archive_member(raw_name);
            if (sanitized && sanitized->path().generic_string() == member_path) {
                return read_current_libarchive_entry(a.get());
            }
        }
    } catch (...) {
        return std::nullopt;
    }
    return std::nullopt;
#else
    // Запасной путь через извлечение во временный буфер (ZIP stored/deflate)
    if (fmt == ArchiveFormat::Zip) {
        std::ifstream in(archive, std::ios::binary);
        while (in) {
            uint8_t hdr[30]{};
            in.read(reinterpret_cast<char*>(hdr), 30);
            if (in.gcount() < 30) break;
            uint32_t sig = read_u32_le(hdr);
            if (sig != 0x04034b50u) break;
            uint16_t flags = static_cast<uint16_t>(read_u16_le(hdr + 6));
            uint16_t method = static_cast<uint16_t>(read_u16_le(hdr + 8));
            uint32_t comp_size = read_u32_le(hdr + 18);
            uint32_t uncomp_size = read_u32_le(hdr + 22);
            uint16_t name_len = static_cast<uint16_t>(read_u16_le(hdr + 26));
            uint16_t extra_len = static_cast<uint16_t>(read_u16_le(hdr + 28));
            std::string name(name_len, '\0');
            in.read(name.data(), name_len);
            in.seekg(extra_len, std::ios::cur);
            std::string comp(comp_size, '\0');
            if (comp_size > 0) in.read(comp.data(), comp_size);
            if (flags & 0x0008u) {
                uint8_t dd[4]{};
                in.read(reinterpret_cast<char*>(dd), 4);
                if (in.gcount() == 4 && read_u32_le(dd) == 0x08074b50u) {
                    in.seekg(12, std::ios::cur);
                } else {
                    in.seekg(8, std::ios::cur);
                }
            }
            if (name == member_path) {
                if (method == 0) return comp;
                if (method == 8) {
                    std::string out(uncomp_size, '\0');
                    z_stream zs{};
                    zs.next_in = reinterpret_cast<Bytef*>(comp.data());
                    zs.avail_in = static_cast<uInt>(comp.size());
                    zs.next_out = reinterpret_cast<Bytef*>(out.data());
                    zs.avail_out = static_cast<uInt>(out.size());
                    if (inflateInit2(&zs, -MAX_WBITS) == Z_OK) {
                        inflate(&zs, Z_FINISH);
                        out.resize(zs.total_out);
                        inflateEnd(&zs);
                        return out;
                    }
                }
            }
        }
    }
    return std::nullopt;
#endif
}

} // namespace yv::extract
