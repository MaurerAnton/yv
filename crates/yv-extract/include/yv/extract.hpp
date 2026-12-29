#pragma once

// yv-extract: порт uv-extract 0.14.0 (C++20)
// Нативное потоковое извлечение архивов (ZIP, tar.gz, tar.bz2, tar.xz, tar.zst, tar, tar.lzma),
// проверка безопасности путей (Zip-Slip), потоковые хеши и детерминированный dirhash (BLAKE3).
// Пространство имён: yv::extract

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "yv/distribution_filename.hpp"

namespace yv::extract {

namespace fs = std::filesystem;

// ============================================================================
// Ошибки извлечения (паритет с uv-extract/src/error.rs)
// ============================================================================

class ExtractError : public std::runtime_error {
public:
    enum class Kind {
        Io,
        ArchiveFormat,
        InvalidArchive,
        BadCrc32,
        BadUncompressedSize,
        BadCompressedSize,
        DuplicateOutputPath,
        MissingLocalFileHeader,
        TrailingContents,
        ZipInZip,
        NonSingularArchive,
        EmptyArchive,
        EmptyFilename,
        UnacceptableFilename,
        UnsupportedCompression,
        UnsafePath,
        SymlinkEscape,
        DirectoryHash,
    };

    Kind reason;
    std::string path_detail;
    uint64_t computed{0};
    uint64_t expected{0};

    ExtractError(Kind k, std::string msg,
                 std::string path = {},
                 uint64_t comp = 0,
                 uint64_t exp = 0)
        : std::runtime_error(std::move(msg))
        , reason(k)
        , path_detail(std::move(path))
        , computed(comp)
        , expected(exp) {}
};

// ============================================================================
// Потоковые хеши (паритет с uv-extract/src/hash.rs)
// ============================================================================

enum class HashAlgorithm {
    Md5,
    Sha256,
    Sha384,
    Sha512,
    Blake2b256,
};

std::string_view hash_algorithm_name(HashAlgorithm algo);

/// Потоковый вычислитель хешей через OpenSSL EVP.
class Hasher {
public:
    explicit Hasher(HashAlgorithm algo);
    ~Hasher();
    Hasher(Hasher&& other) noexcept;
    Hasher& operator=(Hasher&& other) noexcept;
    Hasher(const Hasher&) = delete;
    Hasher& operator=(const Hasher&) = delete;

    void update(const void* data, std::size_t len);
    void update(std::string_view data) { update(data.data(), data.size()); }
    void update(const std::vector<uint8_t>& data) { update(data.data(), data.size()); }

    /// Завершить хеширование и вернуть сырые байты дайджеста.
    std::vector<uint8_t> finalize();
    /// Завершить хеширование и вернуть нижний hex-дайджест.
    std::string finalize_hex();

    HashAlgorithm algorithm() const noexcept { return algo_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    HashAlgorithm algo_;
};

std::string bytes_to_hex(const uint8_t* data, std::size_t len);
std::vector<uint8_t> hex_to_bytes(std::string_view hex);
std::string sha256_hex(std::string_view data);
std::string sha256_file_hex(const fs::path& path);

// ============================================================================
// BLAKE3 и Dirhash (паритет с uv-extract/src/dirhash.rs)
// ============================================================================

using Blake3Hash = std::array<uint8_t, 32>;

/// Стандартный BLAKE3-хеш байт.
Blake3Hash blake3_hash(const void* data, std::size_t len);
Blake3Hash blake3_hash(std::string_view data);

/// BLAKE3 в режиме derive_key с контекстной строкой (используется для директорий).
Blake3Hash blake3_derive_key(std::string_view context, const void* data, std::size_t len);
Blake3Hash blake3_derive_key(std::string_view context, std::string_view data);

std::string blake3_to_hex(const Blake3Hash& hash);

/// Потоковый BLAKE3-хешер (используется при извлечении файлов и хешировании каталогов).
class Blake3StreamingHasher {
public:
    Blake3StreamingHasher();
    ~Blake3StreamingHasher();
    Blake3StreamingHasher(Blake3StreamingHasher&& other) noexcept;
    Blake3StreamingHasher& operator=(Blake3StreamingHasher&& other) noexcept;
    Blake3StreamingHasher(const Blake3StreamingHasher&) = delete;
    Blake3StreamingHasher& operator=(const Blake3StreamingHasher&) = delete;

    void update(const void* data, std::size_t len);
    void update(std::string_view data) { update(data.data(), data.size()); }
    Blake3Hash finalize();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Нормализовать относительный путь для dirhash (Unix-разделители '/').
std::string normalize_dirhash_path(std::string_view path);

/// Дерево каталога в памяти (паритет с uv_extract::dirhash::DirhashTree).
class DirhashTree {
public:
    DirhashTree() = default;
    DirhashTree(const DirhashTree&) = default;
    DirhashTree& operator=(const DirhashTree&) = default;

    /// Добавить файл с уже вычисленным BLAKE3-хешем. Ошибка при дубликате или конфликте с каталогом.
    void add_file(std::string_view path, const Blake3Hash& hash);

    /// Вставить или обновить файл. Ошибка, если путь указывает на каталог.
    void update_file(std::string_view path, const Blake3Hash& hash);

    /// Добавить пустой каталог. Повторное добавление допустимо; конфликт с файлом — ошибка.
    void add_empty_dir(std::string_view path);

    /// Имена непосредственных подкаталогов в лексикографическом порядке.
    std::vector<std::string> directories() const;

    /// Вычислить корневой dirhash дерева.
    Blake3Hash hash() const;

    bool empty() const { return _entries.empty(); }

private:
    struct Entry {
        bool is_dir{false};
        Blake3Hash file_hash{};
        std::shared_ptr<DirhashTree> dir;
    };

    DirhashTree* ensure_dir_component(const std::string& component, std::string_view full_path);
    std::map<std::string, Entry> _entries;
};

/// Вычислить dirhash файла или дерева каталогов на диске (симлинки разрешаются, циклы отклоняются).
Blake3Hash dirhash_path(const fs::path& path);

// ============================================================================
// Валидация и нормализация путей архива (паритет с archive_path.rs и lib.rs)
// ============================================================================

/// Проверить имя члена архива на допустимость (не пустое, без управляющих символов).
/// Бросает ExtractError при недопустимом имени.
void validate_archive_member_name(std::string_view name);

/// Проверено ли отключение строгой валидации ZIP через UV_INSECURE_NO_ZIP_VALIDATION.
bool insecure_no_validate();

/// Нормализованный относительный путь, безопасный для извлечения внутри корня.
class SanitizedArchivePath {
public:
    /// Нормализовать имя члена архива. Небезопасные имена (выход за корень, абсолютные) возвращают nullopt.
    static std::optional<SanitizedArchivePath> from_archive_member(std::string_view file_name);

    const fs::path& path() const noexcept { return _path; }
    const fs::path& as_path() const noexcept { return _path; }

    bool operator==(const SanitizedArchivePath& other) const = default;

private:
    explicit SanitizedArchivePath(fs::path p) : _path(std::move(p)) {}
    fs::path _path;
};

/// Проверить, остаётся ли цель симлинка внутри корневой директории извлечения.
bool is_symlink_target_safe(const fs::path& symlink_rel_path,
                            std::string_view target,
                            const fs::path& dest_root);

// ============================================================================
// Форматы архивов и опции извлечения
// ============================================================================

enum class ArchiveFormat {
    Zip,
    TarGz,
    TarBz2,
    TarXz,
    TarZst,
    Tar,
    TarLzma,
};

/// Определить формат архива по расширению файла (совместимость с uv-extract).
ArchiveFormat detect(const std::string& path);

/// Определить формат по расширению (с поддержкой SourceDistExtension), nullopt если не распознано.
std::optional<ArchiveFormat> detect_from_extension(const fs::path& path);

/// Определить формат по магическим байтам начала файла, nullopt если не удалось.
std::optional<ArchiveFormat> detect_from_magic(const uint8_t* data, std::size_t len);

/// Определить формат архива: сначала по магическим байтам файла, затем по расширению.
std::optional<ArchiveFormat> detect_format(const fs::path& path);

std::string_view archive_format_name(ArchiveFormat fmt);

struct ExtractOptions {
    std::size_t strip_components{0};
    bool preserve_permissions{false};
    bool validate_paths{true};
    bool compute_hashes{false};
    bool preserve_mtime{false};

    ExtractOptions& with_strip_components(std::size_t n) {
        strip_components = n;
        return *this;
    }
    ExtractOptions& with_preserve_permissions(bool v) {
        preserve_permissions = v;
        return *this;
    }
    ExtractOptions& with_validate_paths(bool v) {
        validate_paths = v;
        return *this;
    }
    ExtractOptions& with_compute_hashes(bool v) {
        compute_hashes = v;
        return *this;
    }
    ExtractOptions& with_preserve_mtime(bool v) {
        preserve_mtime = v;
        return *this;
    }
};

struct ExtractResult {
    std::vector<fs::path> extracted_files;
    uint64_t total_bytes{0};
    std::string sha256_hex;
    std::optional<fs::path> top_level_dir;
    std::optional<DirhashTree> dirhash_tree;
};

struct ArchiveEntryInfo {
    std::string path;
    uint64_t size{0};
    uint64_t compressed_size{0};
    bool is_dir{false};
    bool is_symlink{false};
    std::optional<std::string> symlink_target;
    std::optional<uint32_t> crc32;
};

// ============================================================================
// Публичные функции извлечения
// ============================================================================

/// Обратная совместимость: извлечь архив в каталог dest заданного формата (true при успехе).
bool extract(const std::string& archive, const std::string& dest, ArchiveFormat fmt);

/// Обратная совместимость: извлечь архив с автоопределением формата (true при успехе).
bool extract_archive(const std::string& archive, const std::string& dest);

/// Потоковое извлечение ZIP с опциями (нативный libarchive + zlib fallback).
ExtractResult extract_zip(const fs::path& archive,
                          const fs::path& dest,
                          const ExtractOptions& options = {});

/// Потоковое извлечение TAR (включая сжатые форматы) с опциями.
ExtractResult extract_tar(const fs::path& archive,
                          const fs::path& dest,
                          const ExtractOptions& options = {});

/// Извлечь архив заданного формата с полными опциями и результатом.
ExtractResult extract_archive_with_options(const fs::path& archive,
                                           const fs::path& dest,
                                           ArchiveFormat fmt,
                                           const ExtractOptions& options = {});

/// Извлечь архив с автоопределением формата и полными опциями.
ExtractResult extract_archive_with_options(const fs::path& archive,
                                           const fs::path& dest,
                                           const ExtractOptions& options = {});

/// Извлечь архив во временный каталог под cache_builds_dir и вернуть результат с путём.
ExtractResult extract_to_temp_and_persist(const fs::path& archive,
                                          const fs::path& cache_builds_dir,
                                          const ExtractOptions& options = {});

/// Вернуть список путей содержимого архива (совместимость со старым API).
std::vector<std::string> list_contents(const std::string& archive);

/// Детальная информация о записях архива.
std::vector<ArchiveEntryInfo> list_entries(const fs::path& archive);

/// Прочитать содержимое одного файла из архива без распаковки на диск.
std::optional<std::string> read_file_from_archive(const fs::path& archive,
                                                  std::string_view member_path);

/// Извлечь единственный верхнеуровневый каталог (паритет с uv_extract::strip_component).
fs::path strip_component(const fs::path& source);

} // namespace yv::extract
