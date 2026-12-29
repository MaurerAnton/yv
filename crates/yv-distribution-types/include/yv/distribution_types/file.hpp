#pragma once

// yv-distribution-types: метаданные файла дистрибутива, политика хэшей,
// фильтр ExcludeNewer и локации файлов (порт uv-distribution-types::file).

#include "yv/distribution_types/index.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pypi_types/hash.hpp"
#include "yv/pypi_types/simple_json.hpp"
#include "yv/redacted.hpp"

#include <chrono>
#include <compare>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace yv::dist {

// ============================================================
// FileLocation — относительный или абсолютный URL файла дистрибутива
// ============================================================

class FileLocation {
public:
    enum class Kind : std::uint8_t {
        RelativeUrl,
        AbsoluteUrl,
    };

    FileLocation() = default;

    static FileLocation relative(std::string path) {
        FileLocation loc;
        loc.kind_ = Kind::RelativeUrl;
        loc.value_ = std::move(path);
        return loc;
    }

    static FileLocation absolute(std::string url) {
        FileLocation loc;
        loc.kind_ = Kind::AbsoluteUrl;
        loc.value_ = std::move(url);
        return loc;
    }

    /// Разрешить локацию относительно базового URL индекса.
    yv::DisplaySafeUrl resolve(const IndexUrl& base) const;

    Kind kind() const noexcept { return kind_; }
    bool is_relative() const noexcept { return kind_ == Kind::RelativeUrl; }
    bool is_absolute() const noexcept { return kind_ == Kind::AbsoluteUrl; }
    const std::string& raw() const noexcept { return value_; }

    std::string to_string() const { return value_; }

    auto operator<=>(const FileLocation&) const = default;
    bool operator==(const FileLocation&) const = default;

private:
    Kind kind_{Kind::RelativeUrl};
    std::string value_;
};

// ============================================================
// File — метаданные файла дистрибутива в индексе
// ============================================================

class File {
public:
    File() = default;

    /// Конструктор обратной совместимости (filename, size, sha256, upload_time).
    File(std::string filename,
         std::uint64_t size,
         std::string sha256,
         std::chrono::system_clock::time_point upload_time = {});

    /// Полный конструктор с локацией и полями PEP 691 / 714.
    File(std::string filename,
         FileLocation url_location,
         yv::pypi::Hashes hashes,
         std::optional<yv::VersionSpecifiers> requires_python = std::nullopt,
         std::optional<std::uint64_t> size = std::nullopt,
         std::optional<int64_t> upload_time_utc_ms = std::nullopt,
         std::optional<yv::pypi::Yanked> yanked = std::nullopt,
         std::optional<yv::pypi::CoreMetadataField> dist_info_metadata = std::nullopt);

    /// Построить из записи Simple API PEP 691.
    static File from_simple_metadatum(const yv::pypi::SimpleMetadatum& meta);

    const std::string& filename() const noexcept { return filename_; }
    std::uint64_t size() const noexcept { return size_; }
    const std::string& sha256() const noexcept { return sha256_; }
    std::chrono::system_clock::time_point upload_time() const noexcept { return upload_time_; }
    std::optional<int64_t> upload_time_utc_ms() const noexcept { return upload_time_utc_ms_; }

    const FileLocation& url_value() const noexcept { return url_; }
    const FileLocation& url() const noexcept { return url_; }
    const yv::pypi::Hashes& hashes() const noexcept { return hashes_; }
    std::optional<yv::VersionSpecifiers> requires_python() const noexcept { return requires_python_; }
    const std::optional<yv::pypi::Yanked>& yanked() const noexcept { return yanked_; }
    bool is_yanked() const noexcept { return yanked_.has_value() && yanked_->is_yanked(); }
    std::optional<std::string_view> yanked_reason() const noexcept;

    const std::optional<yv::pypi::CoreMetadataField>& dist_info_metadata() const noexcept {
        return dist_info_metadata_;
    }
    bool has_dist_info_metadata() const noexcept {
        return dist_info_metadata_.has_value() && dist_info_metadata_->available();
    }

    std::string to_string() const;

    bool operator==(const File&) const = default;

private:
    std::string filename_;
    FileLocation url_;
    yv::pypi::Hashes hashes_;
    std::optional<yv::VersionSpecifiers> requires_python_;
    std::uint64_t size_{0};
    std::string sha256_;
    std::chrono::system_clock::time_point upload_time_{};
    std::optional<int64_t> upload_time_utc_ms_;
    std::optional<yv::pypi::Yanked> yanked_;
    std::optional<yv::pypi::CoreMetadataField> dist_info_metadata_;
};

// ============================================================
// ExcludeNewer — отсечение файлов новее указанной даты (RFC 3339)
// ============================================================

class ExcludeNewer {
public:
    using TimePoint = std::chrono::system_clock::time_point;
    using PackageOverrides = std::map<yv::PackageName, TimePoint, yv::PackageName::Hash>;

    ExcludeNewer() = default;
    explicit ExcludeNewer(TimePoint cutoff);

    /// Конструктор с переопределениями по конкретным пакетам.
    ExcludeNewer(TimePoint cutoff, PackageOverrides package_overrides);

    /// Разбор значения в формате RFC 3339 (например, `2024-01-01T00:00:00Z`).
    static std::optional<ExcludeNewer> parse_rfc3339(std::string_view timestamp);

    /// Форматирование момента времени в строку RFC 3339 UTC.
    static std::string format_rfc3339(TimePoint tp);

    const TimePoint& cutoff() const noexcept { return cutoff_; }
    bool is_set() const noexcept { return is_set_; }
    const PackageOverrides& package_overrides() const noexcept { return package_overrides_; }

    /// Проверить, исключён ли файл по времени загрузки (базовый метод совместимости).
    bool excludes(TimePoint upload_time) const noexcept;

    /// Проверить, исключён ли файл с учётом переопределения для пакета.
    bool is_excluded(std::optional<TimePoint> upload_time) const noexcept;
    bool is_excluded(const yv::PackageName& package,
                     std::optional<TimePoint> upload_time) const noexcept;

private:
    TimePoint cutoff_{};
    bool is_set_{false};
    PackageOverrides package_overrides_;
};

// ============================================================
// HashPolicy — политика работы с хэшами дистрибутивов
// ============================================================

enum class HashPolicy : std::uint8_t {
    None,      // Без проверки хэшей
    Generate,  // Генерировать и сохранять хэши
    Require,   // Требовать наличие хэшей (совместимость)
    Verify,    // Проверять хэши (совместимость)
    Validate,  // Валидировать хэши (апстрим-имя uv 0.14.0)
};

inline std::string_view hash_policy_str(HashPolicy p) noexcept {
    switch (p) {
        case HashPolicy::None:     return "none";
        case HashPolicy::Generate: return "generate";
        case HashPolicy::Require:  return "require";
        case HashPolicy::Verify:   return "validate";
        case HashPolicy::Validate: return "validate";
    }
    return "none";
}

} // namespace yv::dist
