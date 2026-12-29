#pragma once

// yv-build-backend: детерминированные примитивы ZIP (wheel) и TAR.GZ (sdist) на базе ZLIB и OpenSSL
// Порт uv-build-backend::wheel / source_dist writer

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace yv::build_backend {

// ============================================================================
// Криптографические и контрольные суммы
// ============================================================================

/// SHA-256 сырых байтов (32 байта).
std::vector<uint8_t> sha256_bytes(const void* data, std::size_t len);

/// SHA-256 в hex (64 символа нижнего регистра).
std::string sha256_hex(const void* data, std::size_t len);
std::string sha256_hex(std::string_view data);

/// SHA-256 в base64url без padding (формат PEP 427 RECORD, 43 символа).
std::string sha256_base64url_nopad(const void* data, std::size_t len);
std::string sha256_base64url_nopad(std::string_view data);

/// CRC-32 (IEEE 802.3) через ZLIB.
std::uint32_t crc32_bytes(const void* data, std::size_t len);

/// Сжатие raw DEFLATE (windowBits = -15) для ZIP-записей.
std::vector<uint8_t> deflate_raw(const void* data, std::size_t len, int level = 6);

/// Сериализация в gzip-поток (windowBits = 15 + 16).
std::vector<uint8_t> gzip_compress(const void* data, std::size_t len, int level = 6);

/// Определить детерминированное время сборки (Unix epoch секунд).
/// Учитывает переменную окружения `SOURCE_DATE_EPOCH`, иначе возвращает `1580601600` (2020-02-02 UTC).
std::int64_t deterministic_build_epoch();

// ============================================================================
// ZipDeterministicWriter: чистый C++ детерминированный ZIP-писатель (PEP 427)
// ============================================================================

class ZipDeterministicWriter {
public:
    explicit ZipDeterministicWriter(std::int64_t mtime_epoch = deterministic_build_epoch());

    /// Добавить файл (или каталог при `is_dir == true`).
    /// `path_in_archive` использует прямые слэши `/`.
    /// `executable` задаёт права `0755` (иначе `0644`).
    void add_entry(std::string path_in_archive,
                   const void* data,
                   std::size_t size,
                   bool executable = false,
                   bool is_dir = false);

    /// Прочитать файл с диска и добавить как запись архива.
    void add_file_from_disk(const std::filesystem::path& disk_path,
                            std::string path_in_archive,
                            bool executable = false);

    /// Добавить запись из строки.
    void add_string(std::string path_in_archive,
                    std::string_view content,
                    bool executable = false);

    /// Завершить архив (записать central directory и EOCD) в `output_path`.
    void finish(const std::filesystem::path& output_path);

    /// Список записей `(path, sha256_b64, size_bytes)` для `RECORD`.
    const std::vector<std::tuple<std::string, std::string, std::uint64_t>>& records() const {
        return records_;
    }

private:
    std::vector<std::uint8_t> body_;
    std::int64_t mtime_epoch_;
    std::vector<std::tuple<std::string, std::string, std::uint64_t>> records_;
    struct CentralEntry {
        std::string name;
        std::uint32_t crc32{0};
        std::uint32_t comp_size{0};
        std::uint32_t uncomp_size{0};
        std::uint32_t local_header_offset{0};
        std::uint16_t method{0};
        std::uint32_t external_attrs{0};
        bool is_dir{false};
    };
    std::vector<CentralEntry> entries_;
    std::uint32_t current_offset_{0};
};

// ============================================================================
// TarGzDeterministicWriter: чистый C++ детерминированный POSIX ustar TAR + GZIP
// ============================================================================

class TarGzDeterministicWriter {
public:
    explicit TarGzDeterministicWriter(std::int64_t mtime_epoch = deterministic_build_epoch());

    /// Добавить файл в tar-поток.
    void add_file(std::string path_in_archive,
                  const void* data,
                  std::size_t size,
                  bool executable = false);

    /// Прочитать файл с диска и добавить в tar-поток.
    void add_file_from_disk(const std::filesystem::path& disk_path,
                            std::string path_in_archive,
                            bool executable = false);

    /// Добавить строку как файл в tar-поток.
    void add_string(std::string path_in_archive,
                    std::string_view content,
                    bool executable = false);

    /// Завершить tar-поток (добавить два 512-байтных нулевых блока), сжать gzip и записать в `output_path`.
    void finish(const std::filesystem::path& output_path);

private:
    std::int64_t mtime_epoch_;
    std::vector<std::uint8_t> tar_buffer_;
};

} // namespace yv::build_backend
