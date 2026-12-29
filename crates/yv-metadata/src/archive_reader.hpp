#pragma once

// Внутренний заголовок крейта yv-metadata: чтение CoreMetadata из архива и dist-info.

#include "yv/metadata.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace yv::metadata::detail {

/// Удалить завершающие слеши и слэши в пути.
std::string strip_trailing_slash(std::string_view s);

/// Извлечь базовое имя (последний компонент пути).
std::string basename_of(std::string_view s);

/// Прочитать файл целиком в двоичном режиме.
std::optional<std::string> read_file_bytes(const std::filesystem::path& p);

/// Определить ожидаемый DistInfoStem из имени wheel/sdist файла.
std::optional<DistInfoStem> expected_stem_from_filename(std::string_view filename);

/// Прочитать и валидировать CoreMetadata из архива на диске.
std::variant<yv::pypi::CoreMetadata, MetadataError> read_archive_from_disk(
    const std::filesystem::path& archive_path,
    const std::string& filename_str,
    const std::optional<DistInfoStem>& expected_stem);

/// Создать временный файл архива с указанным содержимым и вернуть его путь.
/// Удаляется автоматически при разрушении объекта (RAII).
class TempArchiveFile {
public:
    TempArchiveFile(std::string_view filename, std::string_view bytes);
    ~TempArchiveFile();

    TempArchiveFile(const TempArchiveFile&) = delete;
    TempArchiveFile& operator=(const TempArchiveFile&) = delete;

    bool valid() const noexcept { return valid_; }
    const std::filesystem::path& path() const noexcept { return fs_path_; }

private:
    std::filesystem::path fs_path_;
    bool valid_{false};
};

} // namespace yv::metadata::detail
