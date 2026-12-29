#pragma once

// yv-build-backend: метаданные PEP 621 -> Core Metadata 2.4
// Порт uv-build-backend::metadata

#include "yv/build_backend/settings.hpp"
#include "yv/globfilter.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace yv::build_backend {

// ============================================================================
// Вспомогательные структуры PEP 621
// ============================================================================

/// Контактное лицо из `[project].authors` / `[project].maintainers`.
struct ContactInfo {
    std::optional<std::string> name;
    std::optional<std::string> email;

    /// Форматирование в RFC 822 значение заголовка (`"Name <email>"`, `"email"` или `"Name"`).
    std::string to_rfc822() const;
};

/// Лицензия PEP 639: либо SPDX-выражение, либо legacy-текст/файл.
struct LicenseInfo {
    std::optional<std::string> spdx_expression;
    std::optional<std::string> text;
    std::optional<std::string> file;

    bool is_empty() const {
        return !spdx_expression && !text && !file;
    }
};

/// Описание README из `[project].readme`.
struct ReadmeSpec {
    /// Путь относительно корня проекта (или абсолютный).
    std::filesystem::path path;
    /// MIME-тип содержимого (`text/markdown`, `text/plain`, ...).
    std::string content_type;
    /// Явно заданная кодировка (по умолчанию UTF-8).
    std::optional<std::string> charset;
    /// Содержимое README.
    std::string description;

    /// Формат заголовка `Description-Content-Type` (с charset, если не UTF-8).
    std::string description_content_type_header() const;
};

/// Точка входа из `[project.scripts]`, `[project.gui-scripts]` или `[project.entry-points]`.
struct EntryPoint {
    std::string group;
    std::string name;
    std::string value;
};

/// Секция `[build-system]` из `pyproject.toml`.
struct BuildSystem {
    std::vector<std::string> requires_;
    std::optional<std::string> build_backend;
    std::optional<std::string> backend_path;
};

/// Полные метаданные проекта, разобранные из `pyproject.toml` и исходников.
struct PyProjectMetadata {
    /// Имя пакета (PEP 503 нормализованное).
    yv::PackageName name;

    /// Версия пакета (PEP 440).
    yv::Version version;

    /// Краткое описание (`project.description` -> `Summary`).
    std::optional<std::string> summary;

    /// Содержимое README и его content-type.
    std::optional<ReadmeSpec> readme;

    /// `Requires-Python`.
    std::optional<std::string> requires_python;

    /// Лицензия (`License`, `License-Expression`, `License-File`).
    LicenseInfo license;

    /// Паттерны файлов лицензий PEP 639 (`project.license-files`).
    std::vector<yv::globfilter::PortableGlob> license_files_globs;

    /// Фактические пути файлов лицензий относительно корня проекта (вычисляются при валидации).
    std::vector<std::filesystem::path> license_files;

    /// Авторы и сопровождающие.
    std::vector<ContactInfo> authors;
    std::vector<ContactInfo> maintainers;

    /// Ключевые слова.
    std::vector<std::string> keywords;

    /// Классификаторы.
    std::vector<std::string> classifiers;

    /// Ссылки проекта (`[project.urls]`).
    std::vector<std::pair<std::string, std::string>> urls;

    /// Обязательные зависимости (`Requires-Dist`).
    std::vector<std::string> dependencies;

    /// Дополнительные зависимости (`optional-dependencies`).
    std::vector<std::pair<std::string, std::vector<std::string>>> optional_dependencies;

    /// Скрипты CLI (`entry_points.txt` группа `console_scripts`).
    std::map<std::string, std::string> scripts;

    /// GUI-скрипты (`entry_points.txt` группа `gui_scripts`).
    std::map<std::string, std::string> gui_scripts;

    /// Произвольные точки входа (`[project.entry-points.<group>]`).
    std::map<std::string, std::map<std::string, std::string>> entry_points;

    /// Динамические поля (`project.dynamic`).
    std::vector<std::string> dynamic;

    /// Секция `[build-system]`.
    BuildSystem build_system;

    /// Версия метаданных Core Metadata (по умолчанию `2.4`).
    std::string metadata_version{"2.4"};

    /// Разобрать `pyproject.toml` из каталога проекта вместе с README и license-файлами.
    static PyProjectMetadata from_source_tree(const std::filesystem::path& source_tree);

    /// Разобрать `pyproject.toml` из строки (README и license-файлы не читаются с диска,
    /// если не передан `source_tree`).
    static PyProjectMetadata from_pyproject_toml(std::string_view content,
                                                 const std::filesystem::path& source_tree = {});

    /// Проверить корректность полей перед сериализацией (динамические поля, зависимости и т.д.).
    void validate() const;

    /// Сериализовать в строку Core Metadata 2.4 (`METADATA` / `PKG-INFO`).
    std::string to_core_metadata_string() const;

    /// Сериализовать в содержимое `entry_points.txt`.
    std::string to_entry_points_txt() const;

    /// Сериализовать в содержимое `WHEEL`.
    /// `tag` — например `"py3-none-any"`, `generator` — `"yv-build-backend"`.
    std::string to_wheel_file_string(std::string_view tag = "py3-none-any",
                                     std::string_view generator = "yv-build-backend") const;

    /// Полное имя каталога `.dist-info`: `<norm_name>-<version>.dist-info`.
    std::string dist_info_dir_name() const;

    /// Определить MIME-тип по расширению файла (`.md`, `.rst`, `.txt` / произвольный).
    static std::string detect_content_type(const std::filesystem::path& path,
                                           const std::optional<std::string>& explicit_type);
};

/// Сгенерировать строку `RECORD` (CSV) для wheel.
/// `records` — список троек `(path, sha256_base64url_nopad, size_bytes)`.
std::string format_record_csv(const std::vector<std::tuple<std::string, std::string, std::uint64_t>>& records);

} // namespace yv::build_backend
