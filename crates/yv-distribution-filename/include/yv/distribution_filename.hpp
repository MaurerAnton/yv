#pragma once

// yv-distribution-filename: порт uv-distribution-filename 0.14.0
// Разбор имён wheel- и sdist-дистрибутивов, .egg-info, build-тегов, PEP 825 variant labels
// и расширенных тегов из WHEEL.
// Пространство имён: yv::filename

#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/platform_tags.hpp"
#include "yv/cache_key.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

namespace yv::filename {

// ============================================================================
// BuildTag (PEP 427)
// ============================================================================

struct BuildTagError : std::runtime_error {
    enum class Kind : uint8_t { Empty, NoLeadingDigit, InvalidCharacters, ParseInt };
    Kind reason{Kind::Empty};

    BuildTagError(Kind k, const std::string& msg)
        : std::runtime_error(msg), reason(k) {}
};

/// Необязательный build-тег wheel-файла.
/// Должен начинаться с цифры; лексикографический порядок (число, суффикс).
struct BuildTag {
    uint64_t number{0};
    std::optional<std::string> suffix;

    BuildTag() = default;
    BuildTag(uint64_t num, std::optional<std::string> suf = std::nullopt)
        : number(num), suffix(std::move(suf)) {}

    static std::variant<BuildTag, BuildTagError> parse(std::string_view s);
    static BuildTag parse_or_throw(std::string_view s);

    std::string to_string() const;

    /// Порядок PEP 427 / Rust derive(Ord): сначала number (u64), затем suffix (None < Some).
    std::strong_ordering operator<=>(const BuildTag& other) const {
        if (auto cmp = number <=> other.number; cmp != 0) return cmp;
        if (!suffix.has_value() && !other.suffix.has_value()) return std::strong_ordering::equal;
        if (!suffix.has_value()) return std::strong_ordering::less;
        if (!other.suffix.has_value()) return std::strong_ordering::greater;
        return *suffix <=> *other.suffix;
    }
    bool operator==(const BuildTag& other) const = default;
};

// ============================================================================
// VariantLabel (PEP 825)
// ============================================================================

struct InvalidVariantLabel : std::runtime_error {
    enum class Kind : uint8_t { Empty, InvalidCharacters };
    Kind reason{Kind::Empty};
    char invalid_char{'\0'};

    InvalidVariantLabel(Kind k, const std::string& msg, char ch = '\0')
        : std::runtime_error(msg), reason(k), invalid_char(ch) {}
};

/// Метка варианта сборки wheel (PEP 825), например `x86_64_v3_openblas`.
struct VariantLabel {
    std::string value;

    VariantLabel() = default;
    explicit VariantLabel(std::string v) : value(std::move(v)) {}

    static std::variant<VariantLabel, InvalidVariantLabel> parse(std::string_view s);
    static VariantLabel parse_or_throw(std::string_view s);

    const std::string& to_string() const { return value; }
    bool operator==(const VariantLabel&) const = default;
    std::strong_ordering operator<=>(const VariantLabel&) const = default;
};

// ============================================================================
// Расширения дистрибутивов (extension.rs)
// ============================================================================

/// Устаревшие/расширенные расширения исходных дистрибутивов.
enum class LegacySourceDistExtension : uint8_t {
    Tar,
    TarBz2,
    TarLz,
    TarLzma,
    TarXz,
    TarZst,
    Tbz,
    Tgz,
    Tlz,
    Txz,
    Zip,
};

/// Расширение исходного дистрибутива (sdist).
enum class SourceDistExtension : uint8_t {
    TarGz,
    Tar,
    TarBz2,
    TarLz,
    TarLzma,
    TarXz,
    TarZst,
    Tbz,
    Tgz,
    Tlz,
    Txz,
    Zip,
};

/// Расширение файла дистрибутива: колесо (.whl) или исходник.
struct DistExtension {
    enum class Kind : uint8_t { Wheel, Source };
    Kind kind{Kind::Wheel};
    SourceDistExtension source_ext{SourceDistExtension::TarGz};

    static DistExtension wheel() { return DistExtension{Kind::Wheel, SourceDistExtension::TarGz}; }
    static DistExtension source(SourceDistExtension ext) { return DistExtension{Kind::Source, ext}; }

    bool is_wheel() const { return kind == Kind::Wheel; }
    bool is_source() const { return kind == Kind::Source; }

    std::string name() const;

    static std::variant<DistExtension, std::string> from_path(const std::filesystem::path& path);
    static std::variant<DistExtension, std::string> from_path(std::string_view path);

    bool operator==(const DistExtension&) const = default;
    std::strong_ordering operator<=>(const DistExtension&) const = default;
};

std::string_view to_string(SourceDistExtension ext);
std::string_view to_string(LegacySourceDistExtension ext);

/// Извлечь расширение sdist из пути/имени файла.
std::variant<SourceDistExtension, std::string> parse_source_dist_extension(const std::filesystem::path& path);
std::variant<SourceDistExtension, std::string> parse_source_dist_extension(std::string_view path);

/// Соответствует ли расширение PEP 625 (`.tar.gz` или `.zip`).
bool is_pep625_compliant(SourceDistExtension ext);

// ============================================================================
// SourceDistFilename (source_dist.rs)
// ============================================================================

struct SourceDistFilenameError : std::runtime_error {
    enum class Kind : uint8_t {
        Filename,
        Extension,
        Version,
        PackageName,
        Minus,
    };

    std::string filename;
    Kind kind{Kind::Extension};
    std::string expected_package_name;

    SourceDistFilenameError(std::string fn, Kind k, std::string detail = "", std::string expected = "")
        : std::runtime_error("Failed to parse source distribution filename `" + fn + "`: " + detail),
          filename(std::move(fn)), kind(k), expected_package_name(std::move(expected)) {}
};

/// Нормализованное имя исходного дистрибутива.
struct SourceDistFilename {
    yv::PackageName name;
    yv::Version version;
    SourceDistExtension extension{SourceDistExtension::TarGz};

    /// Разбор с проверкой соответствия ожидаемому имени пакета (разрешает дефисы в имени).
    static std::variant<SourceDistFilename, SourceDistFilenameError> parse(
        std::string_view filename,
        SourceDistExtension extension,
        const yv::PackageName& package_name);

    /// Разбор без известного имени пакета (версия не должна содержать дефисов).
    static std::variant<SourceDistFilename, SourceDistFilenameError> parse_normalized_filename(
        std::string_view filename);

    std::string to_string() const;

    bool operator==(const SourceDistFilename&) const = default;
    auto operator<=>(const SourceDistFilename& other) const {
        return std::tie(name, extension) <=> std::tie(other.name, other.extension);
    }
};

// ============================================================================
// EggInfoFilename (egg.rs)
// ============================================================================

struct EggInfoFilenameError : std::runtime_error {
    enum class Kind : uint8_t { InvalidExtension, MissingPackageName, InvalidPackageName, InvalidVersion };
    Kind reason{Kind::InvalidExtension};

    EggInfoFilenameError(Kind k, const std::string& msg)
        : std::runtime_error(msg), reason(k) {}
};

/// Имя файла/каталога `.egg-info` (например, `zstandard-0.22.0-py3.12.egg-info`).
struct EggInfoFilename {
    yv::PackageName name;
    std::optional<yv::Version> version;

    static std::variant<EggInfoFilename, EggInfoFilenameError> parse_stem(std::string_view stem);
    static std::variant<EggInfoFilename, EggInfoFilenameError> parse(std::string_view filename);

    bool operator==(const EggInfoFilename&) const = default;
};

// ============================================================================
// WheelTag / WheelFilename (wheel.rs, wheel_tag.rs)
// ============================================================================

struct WheelFilenameError : std::runtime_error {
    enum class Kind : uint8_t {
        InvalidWheelFileName,
        InvalidVersion,
        InvalidPackageName,
        InvalidBuildTag,
        InvalidLanguageTag,
        InvalidAbiTag,
        InvalidPlatformTag,
        InvalidVariantLabel,
        MissingLanguageTag,
        MissingAbiTag,
        MissingPlatformTag,
        UnexpectedExtension,
    };
    Kind reason{Kind::InvalidWheelFileName};

    WheelFilenameError(Kind k, const std::string& msg)
        : std::runtime_error(msg), reason(k) {}
};

/// Имя wheel-дистрибутива по PEP 427 (+ PEP 825 variant label).
struct WheelFilename {
    yv::PackageName name;
    yv::Version version;
    std::optional<BuildTag> build_tag_value;
    std::vector<yv::tags::LanguageTag> python_tags;
    std::vector<yv::tags::AbiTag> abi_tags;
    std::vector<yv::tags::PlatformTag> platform_tags;
    std::optional<VariantLabel> variant_label;
    /// Исходная строка тегов (сохраняет неподдерживаемые теги, например `cp3`, `manylinux_2_17_x86_64`).
    std::string repr;
    bool has_repr{false};

    WheelFilename() = default;

    /// Конструктор из компонентов одиночного тега.
    WheelFilename(yv::PackageName name,
                  yv::Version version,
                  yv::tags::LanguageTag python_tag,
                  yv::tags::AbiTag abi_tag,
                  yv::tags::PlatformTag platform_tag);

    /// Разбор имени wheel-файла (обязательно с расширением `.whl`).
    static std::variant<WheelFilename, WheelFilenameError> parse(std::string_view filename);

    /// Разбор имени wheel-файла с подсказкой ожидаемого пакета (поддерживает дефисы в имени).
    static std::variant<WheelFilename, WheelFilenameError> parse_with_hint(
        std::string_view filename, const yv::PackageName& hint);

    /// Разбор основы имени wheel-файла без `.whl` (например, `foo-1.2.3-py3-none-any`).
    static std::variant<WheelFilename, WheelFilenameError> parse_from_stem(std::string_view stem);

    /// Проверка совместимости wheel с набором тегов окружения.
    bool is_compatible(const yv::tags::Tags& compatible_tags) const;
    yv::tags::TagCompatibility compatibility(const yv::tags::Tags& compatible_tags) const;
    yv::tags::TagCompatibility tag_compatibility(const yv::tags::Tags& compatible_tags) const;

    bool is_pure_python() const;
    const std::optional<BuildTag>& build_tag() const { return build_tag_value; }
    const std::optional<VariantLabel>& variant() const { return variant_label; }
    const std::vector<yv::tags::LanguageTag>& get_python_tags() const { return python_tags; }
    const std::vector<yv::tags::AbiTag>& get_abi_tags() const { return abi_tags; }
    const std::vector<yv::tags::PlatformTag>& get_platform_tags() const { return platform_tags; }

    /// Часть имени файла без `.whl`.
    std::string stem() const;

    /// Ключ кеша длиной не более 64 символов (паритет с upstream `WheelFilename::cache_key`).
    std::string cache_key() const;

    std::string to_string() const;

    bool operator==(const WheelFilename& other) const;
    std::strong_ordering operator<=>(const WheelFilename& other) const;
};

// ============================================================================
// ExpandedTags (expanded_tags.rs)
// ============================================================================

struct ExpandedTagError : std::runtime_error {
    enum class Kind : uint8_t {
        MissingLanguageTag,
        MissingAbiTag,
        MissingPlatformTag,
        ExtraSegment,
        InvalidLanguageTag,
        InvalidAbiTag,
        InvalidPlatformTag,
    };
    Kind reason{Kind::MissingLanguageTag};

    ExpandedTagError(Kind k, const std::string& msg)
        : std::runtime_error(msg), reason(k) {}
};

/// Набор строк `Tag:` из WHEEL-файла (проверяются независимо, не комбинируются между строками).
struct ExpandedTags {
    struct Entry {
        std::vector<yv::tags::LanguageTag> python_tags;
        std::vector<yv::tags::AbiTag> abi_tags;
        std::vector<yv::tags::PlatformTag> platform_tags;
        std::string repr;
    };

    std::vector<Entry> entries;

    static std::variant<ExpandedTags, ExpandedTagError> parse(const std::vector<std::string_view>& tag_list);
    static std::variant<ExpandedTags, ExpandedTagError> parse_single(std::string_view tag);

    bool is_compatible(const yv::tags::Tags& compatible_tags) const;
    yv::tags::TagCompatibility compatibility(const yv::tags::Tags& compatible_tags) const;

    bool operator==(const ExpandedTags&) const = default;
};

// ============================================================================
// DistFilename (lib.rs)
// ============================================================================

struct DistFilenameError : std::runtime_error {
    enum class Kind : uint8_t {
        NoRecognizedExtension,
        InvalidWheel,
        WheelNameMismatch,
        InvalidSourceDist,
    };
    Kind reason{Kind::NoRecognizedExtension};
    yv::PackageName expected;
    yv::PackageName actual;

    DistFilenameError(Kind k, const std::string& msg)
        : std::runtime_error(msg), reason(k) {}
};

/// Имя файла дистрибутива: либо wheel, либо исходник.
struct DistFilename {
    std::variant<SourceDistFilename, WheelFilename> value;

    DistFilename() : value(SourceDistFilename{}) {}
    DistFilename(SourceDistFilename s) : value(std::move(s)) {}
    DistFilename(WheelFilename w) : value(std::move(w)) {}

    static std::optional<DistFilename> try_from_filename(std::string_view filename,
                                                         const yv::PackageName& package_name);
    static std::variant<DistFilename, DistFilenameError> try_from_filename_with_reason(
        std::string_view filename, const yv::PackageName& package_name);

    static std::optional<DistFilename> try_from_normalized_filename(std::string_view filename);

    const yv::PackageName& name() const;
    const yv::Version& version() const;
    bool is_wheel() const { return std::holds_alternative<WheelFilename>(value); }
    bool is_source() const { return std::holds_alternative<SourceDistFilename>(value); }
    std::string filetype() const { return is_source() ? "sdist" : "bdist_wheel"; }

    std::string to_string() const;

    bool operator==(const DistFilename&) const = default;
    std::strong_ordering operator<=>(const DistFilename& other) const {
        if (value.index() != other.value.index()) {
            return value.index() <=> other.value.index();
        }
        if (is_source()) {
            return std::get<SourceDistFilename>(value) <=> std::get<SourceDistFilename>(other.value);
        }
        return std::get<WheelFilename>(value) <=> std::get<WheelFilename>(other.value);
    }
};

/// Утилита: сравнение ненормализованного имени с ожидаемым нормализованным PackageName
/// (нижний регистр, `_` и `.` -> `-`, без схлопывания последовательностей — как в uv).
bool normalized_package_name_matches(std::string_view actual, const yv::PackageName& expected);

/// Строка с подчёркиваниями вместо дефисов (аналог `PackageName::as_dist_info_name`).
std::string as_dist_info_name(const yv::PackageName& name);

} // namespace yv::filename
