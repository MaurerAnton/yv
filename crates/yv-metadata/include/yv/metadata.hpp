#pragma once

// yv-metadata: чтение и валидация метаданных дистрибутивов (порт uv-metadata 0.14.0).
// Пространство имён: yv::metadata

#include "yv/distribution_filename.hpp"
#include "yv/distribution_types/dist.hpp"
#include "yv/extract.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pypi_types/metadata.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::metadata {

// ============================================================
// MetadataError — ошибки чтения и валидации метаданных
// ============================================================

struct MetadataError : std::runtime_error {
    enum class Kind : std::uint8_t {
        MissingDistInfo,
        MultipleDistInfo,
        InvalidMetadata,
        VersionMismatch,
        NameMismatch,
        Io,
    };

    Kind kind{Kind::InvalidMetadata};
    std::string path;
    std::string filename;
    std::string expected_name;
    std::string expected_version;
    std::string actual_name;
    std::string actual_version;

    MetadataError(Kind k, const std::string& msg)
        : std::runtime_error(msg), kind(k) {}

    MetadataError(Kind k,
                  const std::string& msg,
                  std::string p,
                  std::string fname = {},
                  std::string exp_name = {},
                  std::string exp_ver = {},
                  std::string act_name = {},
                  std::string act_ver = {})
        : std::runtime_error(msg),
          kind(k),
          path(std::move(p)),
          filename(std::move(fname)),
          expected_name(std::move(exp_name)),
          expected_version(std::move(exp_ver)),
          actual_name(std::move(act_name)),
          actual_version(std::move(act_ver)) {}
};

// ============================================================
// DistInfoStem — основа имени каталога `<name>-<version>.dist-info`
// ============================================================

struct DistInfoStem {
    yv::PackageName name;
    yv::Version version;

    DistInfoStem() = default;
    DistInfoStem(yv::PackageName n, yv::Version v)
        : name(std::move(n)), version(std::move(v)) {}

    /// Разобрать имя файла/каталога `name-version.dist-info` (с расширением или без).
    static std::variant<DistInfoStem, MetadataError> parse(std::string_view filename);

    /// Разобрать с подсказкой ожидаемого имени (для имён с дефисами).
    static std::variant<DistInfoStem, MetadataError> parse_with_hint(
        std::string_view filename, const yv::PackageName& hint);

    /// Каноническое имя каталога `<name>-<version>.dist-info`.
    std::string to_string() const {
        return name.as_str() + "-" + version.to_string() + ".dist-info";
    }

    bool operator==(const DistInfoStem&) const = default;
    auto operator<=>(const DistInfoStem&) const = default;
};

// ============================================================
// Основные функции чтения метаданных
// ============================================================

/// Извлечь и валидировать `CoreMetadata` из архива в памяти (wheel или sdist).
/// Проверяет соответствие имени файла (WheelFilename / SourceDistFilename) и METADATA.
std::variant<yv::pypi::CoreMetadata, MetadataError> read_archive_metadata(
    std::string_view filename, std::string_view bytes);

/// Прочитать и валидировать `CoreMetadata` из wheel-файла на диске.
std::variant<yv::pypi::CoreMetadata, MetadataError> read_wheel_metadata(
    const std::filesystem::path& wheel_path);

/// Прочитать и валидировать `CoreMetadata` из распакованного `.dist-info` каталога
/// или непосредственно файла `METADATA`.
std::variant<yv::pypi::CoreMetadata, MetadataError> read_flat_wheel_metadata(
    const std::filesystem::path& dist_info_path);

/// Валидировать метаданные относительно ожидаемого `DistInfoStem`.
/// При несоответствии возвращает `MetadataError` с Kind::NameMismatch / VersionMismatch.
std::optional<MetadataError> validate_metadata(
    const DistInfoStem& expected,
    const yv::pypi::CoreMetadata& metadata,
    std::string_view filename = {});

// ============================================================
// Обратная совместимость со старым API yv::metadata
// ============================================================

struct PackageMetadata {
    std::string name;
    std::string version;
    std::string summary;
    std::string author;
    std::string license;
    std::string home_page;
    std::vector<std::string> requires_dist;
    std::vector<std::string> classifiers;
};

/// Преобразовать CoreMetadata в legacy PackageMetadata.
PackageMetadata to_package_metadata(const yv::pypi::CoreMetadata& core);

/// Legacy API: прочитать PackageMetadata из каталога `.dist-info` / `.egg-info`.
std::optional<PackageMetadata> from_dist_info(const std::string& path);

/// Legacy API: прочитать PackageMetadata из `.whl` файла.
std::optional<PackageMetadata> from_wheel(const std::string& wheel_path);

} // namespace yv::metadata
