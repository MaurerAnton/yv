#pragma once

// yv-install-wheel: разбор, запись и проверка файлов RECORD (PEP 376 / PEP 427)
// Пространство имён: yv::install

#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace yv::install {

namespace fs = std::filesystem;

// ============================================================================
// Строка файла RECORD (PEP 376)
// ============================================================================

/// Запись одной строки `RECORD`:
/// `path,sha256=<base64url>,size`
struct RecordEntry {
    std::string path;
    std::optional<std::string> hash;
    std::optional<uint64_t> size;

    /// Создать запись по относительному пути и содержимому файла (SHA-256 + размер).
    static RecordEntry from_bytes(const fs::path& relative_path, std::span<const uint8_t> content);
    static RecordEntry from_bytes(const fs::path& relative_path, std::string_view content);

    /// Лексикографическое сравнение (для детерминированной сортировки RECORD).
    bool operator==(const RecordEntry& other) const = default;
    std::strong_ordering operator<=>(const RecordEntry& other) const;
};

// ============================================================================
// Хеширование в формате PEP 376 (OpenSSL EVP + base64url без padding)
// ============================================================================

/// Кодировать байты в base64url без завершающего `=` padding.
std::string base64url_encode_nopad(std::span<const uint8_t> data);

/// Декодировать base64url (допускается как без padding, так и с padding).
std::optional<std::vector<uint8_t>> base64url_decode(std::string_view input);

/// SHA-256 в формате PEP 376 (`<base64url без '='>`).
std::string sha256_base64url(std::span<const uint8_t> data);
std::string sha256_base64url(std::string_view data);
std::string sha256_base64url(const std::vector<uint8_t>& data);

/// Потоковый SHA-256 файла в формате base64url без padding.
std::string sha256_file_base64url(const fs::path& file_path);

/// Сформировать поле хеша `sha256=<base64url>` для содержимого.
std::string format_record_hash(std::span<const uint8_t> data);

// ============================================================================
// Чтение и запись RECORD (CSV без заголовков, экранирование двойными кавычками)
// ============================================================================

/// Прочитать записи RECORD как есть (сохраняя ведущие `/`).
std::vector<RecordEntry> read_record_raw(std::string_view content);
std::vector<RecordEntry> read_record_raw(std::istream& in);

/// Прочитать записи RECORD с нормализацией путей архива (убрать ведущие `/`).
std::vector<RecordEntry> read_record(std::string_view content);
std::vector<RecordEntry> read_record(std::istream& in);

/// Прочитать RECORD из файла (нормализуя пути при normalize_paths == true).
std::vector<RecordEntry> read_record_file(const fs::path& path, bool normalize_paths = true);

/// Записать отсортированные записи RECORD в поток (CSV).
void write_record_entries(std::ostream& out, std::vector<RecordEntry> record);

/// Сериализовать отсортированные записи RECORD в строку CSV.
std::string write_record_entries_to_string(std::vector<RecordEntry> record);

/// Атомарно записать `RECORD` в каталог `.dist-info`.
/// Реализовано через временный файл в том же каталоге + persist_with_retry_sync,
/// чтобы безопасно заменить возможную жёсткую ссылку из кеша.
void write_record_at(const fs::path& dist_info_dir, std::vector<RecordEntry> record);

/// Записать `RECORD` в `site_packages / dist_info_name / "RECORD"`.
void write_record(const fs::path& site_packages,
                  const fs::path& dist_info_name,
                  std::vector<RecordEntry> record);

// ============================================================================
// Проверка и восстановление RECORD
// ============================================================================

/// Проверить, соответствует ли хеш в записи содержимому файла.
bool verify_record_entry_hash(const fs::path& file_path, const RecordEntry& entry);

/// Проверить все записи RECORD относительно каталога `site_packages`.
/// Возвращает true, если все существующие записи прошли проверку хеша и размера.
bool verify_record(const fs::path& site_packages,
                   const std::vector<RecordEntry>& entries,
                   std::vector<std::string>* error_messages = nullptr);

/// Проверить и починить `RECORD` в установленном `.dist-info` каталоге:
/// пересчитывает отсутствующие/битые SHA-256 и размеры файлов, лежащих в `site_packages`.
/// Возвращает обновлённый список записей.
std::vector<RecordEntry> validate_and_heal_record(const fs::path& dist_info_dir,
                                                  const fs::path& site_packages);

// ============================================================================
// Маркер REQUESTED (паритет с uv-install-wheel/src/requested.rs)
// ============================================================================

/// Определить, требует ли установленный дистрибутив обновления маркера `REQUESTED`.
bool needs_requested_update(const fs::path& dist_info_dir, bool requested);

/// Обновить наличие файла `REQUESTED` в `.dist-info` и соответствующую запись в `record`.
/// Возвращает true, если были выполнены изменения.
bool update_requested_marker(const fs::path& site_packages,
                             const fs::path& dist_info_name,
                             bool requested,
                             std::vector<RecordEntry>& record);

} // namespace yv::install
