#pragma once

// yv-pypi-types: метаданные дистрибутивов (PEP 566 / 643 / 685 / 639)
// Порт uv-pypi-types::metadata (CoreMetadata, ResolutionMetadata, Metadata23, BuildRequires)
// Пространство имён: yv::pypi

#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/pypi_types/hash.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

namespace yv::pypi {

// ============================================================================
// MetadataError
// ============================================================================

struct MetadataError : std::runtime_error {
    enum class Kind : uint8_t {
        Decode,
        InvalidPyprojectTomlSyntax,
        InvalidPyprojectTomlSchema,
        MissingName,
        FieldNotFound,
        Pep440VersionError,
        Pep440Error,
        Pep508Error,
        InvalidName,
        InvalidMetadataVersion,
        DuplicateImportName,
        UnsupportedMetadataVersion,
        DynamicField,
        PoetrySyntax,
        RequiresTxtContents,
        DescriptionEncoding,
    };

    Kind kind{Kind::Decode};
    std::string field;

    MetadataError(Kind k, const std::string& msg, std::string f = {})
        : std::runtime_error(msg), kind(k), field(std::move(f)) {}
};

// ============================================================================
// Категории полей Core Metadata (PEP 643)
// ============================================================================

/// Класс обязательности поля для конкретной версии метаданных.
enum class FieldClass : uint8_t {
    Required,
    Optional,
    MultipleUse,
    Deprecated,
    DeprecatedMandatory,
};

/// Разобранная версия `Metadata-Version` в виде (major, minor).
struct MetadataVersion {
    uint8_t major{2};
    uint8_t minor{3};

    static MetadataVersion parse(std::string_view s);
    std::string to_string() const;

    bool operator==(const MetadataVersion&) const = default;
    std::strong_ordering operator<=>(const MetadataVersion&) const = default;
};

/// Проверка класса поля по имени заголовка для указанной версии метаданных (PEP 643).
std::optional<FieldClass> field_class(std::string_view field_name, MetadataVersion version);

/// Каноническое написание имени заголовка (`Metadata-Version`, `Requires-Dist`, ...).
std::string canonical_metadata_field_name(std::string_view field_name);

// ============================================================================
// Keywords / ProjectUrls
// ============================================================================

/// Список ключевых слов проекта (PEP 566 / 643).
struct Keywords {
    std::vector<std::string> values;

    Keywords() = default;
    explicit Keywords(std::vector<std::string> vals) : values(std::move(vals)) {}

    bool empty() const noexcept { return values.empty(); }
    std::size_t size() const noexcept { return values.size(); }

    /// Форматирование в строку заголовка `Keywords:` (через запятую с пробелом).
    std::string as_metadata() const;

    /// Разбор заголовка `Keywords:` (разделители: `,`, `;`, пробел/перенос).
    static Keywords parse(std::string_view raw);

    bool operator==(const Keywords&) const = default;
};

/// Словарь `Project-URL` (сохраняет порядок вставки).
struct ProjectUrls {
    std::vector<std::pair<std::string, std::string>> entries;

    ProjectUrls() = default;
    explicit ProjectUrls(std::vector<std::pair<std::string, std::string>> pairs)
        : entries(std::move(pairs)) {}

    bool empty() const noexcept { return entries.empty(); }
    std::size_t size() const noexcept { return entries.size(); }

    /// Сериализация в список строк `"<label>, <url>"`.
    std::vector<std::string> to_vec_str() const;

    /// Разбор одной строки `"<label>, <url>"`.
    static std::pair<std::string, std::string> parse_entry(std::string_view raw);

    bool operator==(const ProjectUrls&) const = default;
};

// ============================================================================
// CoreMetadata (PEP 566 / 643 / 685 / 639)
// ============================================================================

/// Полный набор полей Core Metadata RFC 822 (`METADATA` / `PKG-INFO`).
struct CoreMetadata {
    std::string metadata_version;
    std::string name;
    std::string version;
    std::string summary;
    std::string description;
    std::string description_content_type;
    std::string keywords;
    std::string home_page;
    std::string author;
    std::string author_email;
    std::string maintainer;
    std::string maintainer_email;
    std::string license;
    std::string license_expression;
    std::vector<std::string> license_files;
    std::vector<std::string> classifiers;
    std::vector<std::pair<std::string, std::string>> project_urls;
    std::string requires_python;
    std::vector<std::string> requires_dist;
    std::vector<std::string> provides_extra;
    std::vector<std::string> dynamic;
    std::vector<std::string> provides_dist;
    std::vector<std::string> obsoletes_dist;

    /// Разбор RFC 822 документа Core Metadata (заголовки со склейкой переносов + тело).
    static CoreMetadata parse(std::string_view input);

    /// Сериализация в RFC 822 Core Metadata (с финальным переводом строки).
    std::string to_string() const;

    /// Преобразовать в строку формата core metadata (2.3 / 2.4).
    std::string core_metadata_format() const;

    bool operator==(const CoreMetadata&) const = default;
};

// ============================================================================
// ResolutionMetadata
// ============================================================================

/// Подмножество Core Metadata, необходимое для разрешения зависимостей.
struct ResolutionMetadata {
    PackageName name;
    Version version;
    std::vector<Requirement> requires_dist;
    std::optional<VersionSpecifiers> requires_python;
    std::vector<ExtraName> provides_extra;
    bool dynamic{false};

    /// Разобрать `METADATA` / `PKG-INFO` в `ResolutionMetadata`.
    static ResolutionMetadata parse_metadata(std::string_view content);

    /// Построить из полного `CoreMetadata`.
    static ResolutionMetadata from_core_metadata(const CoreMetadata& core);

    /// Построить из содержимого `pyproject.toml` (таблица `[project]`).
    static ResolutionMetadata from_pyproject_toml(std::string_view content);

    /// Сериализация в JSON (kebab-case, паритет с uv).
    nlohmann::json to_json() const;
    static ResolutionMetadata from_json(const nlohmann::json& j);

    bool operator==(const ResolutionMetadata&) const = default;
};

// ============================================================================
// Metadata23
// ============================================================================

/// Расширенные метаданные дистрибутива 2.3+ (PEP 566 / 643 / 685 / 639 / 794).
struct Metadata23 {
    std::string metadata_version;
    std::string name;
    std::string version;
    std::vector<std::string> platforms;
    std::vector<std::string> supported_platforms;
    std::optional<std::string> summary;
    std::optional<std::string> description;
    std::optional<std::string> description_content_type;
    std::optional<std::string> keywords;
    std::optional<std::string> home_page;
    std::optional<std::string> download_url;
    std::optional<std::string> author;
    std::optional<std::string> author_email;
    std::optional<std::string> maintainer;
    std::optional<std::string> maintainer_email;
    std::optional<std::string> license;
    std::optional<std::string> license_expression;
    std::vector<std::string> license_files;
    std::vector<std::string> classifiers;
    std::vector<std::string> requires_dist;
    std::vector<std::string> provides_dist;
    std::vector<std::string> obsoletes_dist;
    std::optional<std::string> requires_python;
    std::vector<std::string> requires_external;
    std::vector<std::pair<std::string, std::string>> project_urls;
    std::vector<std::string> provides_extra;
    std::vector<std::string> import_names;
    std::vector<std::string> import_namespaces;
    std::vector<std::string> dynamic;

    static Metadata23 parse(std::string_view content);
    static ResolutionMetadata parse_resolution(std::string_view content);

    std::string core_metadata_format() const;

    bool operator==(const Metadata23&) const = default;
};

// ============================================================================
// Metadata10 (устаревший PKG-INFO)
// ============================================================================

/// Минимальные метаданные PKG-INFO 1.0 / 1.1.
struct Metadata10 {
    PackageName name;
    std::string version;

    static Metadata10 parse_pkg_info(std::string_view content);

    bool operator==(const Metadata10&) const = default;
};

// ============================================================================
// BuildRequires
// ============================================================================

/// Требования сборки из `pyproject.toml` (`[build-system].requires`) или `PKG-INFO`.
struct BuildRequires {
    std::optional<PackageName> name;
    std::vector<Requirement> requires_dist;

    static BuildRequires from_pyproject_toml(std::string_view content,
                                             const std::optional<PackageName>& package_name = std::nullopt);

    bool operator==(const BuildRequires&) const = default;
};

// ============================================================================
// RFC 822 заголовки метаданных (вспомогательные функции)
// ============================================================================

namespace mail_headers {

/// Один заголовок RFC 822 (имя и декодированное значение с развёрнутыми переносами).
struct Header {
    std::string name;
    std::string value;
};

/// Разбор сообщения RFC 822: заголовки до первой пустой строки и тело.
struct Message {
    std::vector<Header> headers;
    std::string body;
};

/// Разбор байтового потока метаданных RFC 822.
Message parse_message(std::string_view content);

/// Поиск первого значения заголовка (без учёта регистра), игнорируя `"UNKNOWN"`.
std::optional<std::string> get_first_value(const Message& msg, std::string_view name);

/// Поиск всех значений заголовка (без учёта регистра), игнорируя `"UNKNOWN"`.
std::vector<std::string> get_all_values(const Message& msg, std::string_view name);

} // namespace mail_headers

} // namespace yv::pypi
