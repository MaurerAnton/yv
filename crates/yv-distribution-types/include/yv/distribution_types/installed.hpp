#pragma once

// yv-distribution-types: установленные и закэшированные дистрибутивы,
// а также общий конверт ResolvedDist (порт uv-distribution-types::installed_dist).

#include "yv/cache_info.hpp"
#include "yv/distribution_types/dist.hpp"
#include "yv/distribution_types/id.hpp"
#include "yv/pypi_types/direct_url.hpp"
#include "yv/pypi_types/hash.hpp"
#include "yv/pypi_types/metadata.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::dist {

// ============================================================
// InstalledDist — установленный в окружение дистрибутив
// ============================================================

struct InstalledRegistryDist {
    std::string name;
    yv::Version version;
    std::filesystem::path path;  // путь к site-packages/<dist>.dist-info или egg-info

    std::string to_string() const;
    bool operator==(const InstalledRegistryDist&) const = default;
};

struct InstalledDirectUrlDist {
    std::string name;
    yv::Version version;
    std::filesystem::path path;
    yv::pypi::DirectUrl direct_url;

    bool is_editable() const noexcept;
    std::string to_string() const;
    bool operator==(const InstalledDirectUrlDist&) const = default;
};

struct InstalledEggInfoFile {
    std::string name;
    yv::Version version;
    std::filesystem::path path;  // путь к <dist>.egg-info файлу

    std::string to_string() const;
    bool operator==(const InstalledEggInfoFile&) const = default;
};

struct InstalledEggInfoDirectory {
    std::string name;
    yv::Version version;
    std::filesystem::path path;  // путь к <dist>.egg-info каталогу

    std::string to_string() const;
    bool operator==(const InstalledEggInfoDirectory&) const = default;
};

struct InstalledLegacyEditable {
    std::string name;
    yv::Version version;
    std::filesystem::path path;  // путь к .egg-link / legacy editable

    std::string to_string() const;
    bool operator==(const InstalledLegacyEditable&) const = default;
};

class InstalledDist {
public:
    using Inner = std::variant<
        InstalledRegistryDist,
        InstalledDirectUrlDist,
        InstalledEggInfoFile,
        InstalledEggInfoDirectory,
        InstalledLegacyEditable>;

    InstalledDist() = default;

    static InstalledDist registry(std::string name, yv::Version version,
                                  std::filesystem::path dist_info_path);
    static InstalledDist direct_url(std::string name, yv::Version version,
                                    std::filesystem::path dist_info_path,
                                    yv::pypi::DirectUrl direct_url);
    static InstalledDist egg_info_file(std::string name, yv::Version version,
                                       std::filesystem::path path);
    static InstalledDist egg_info_directory(std::string name, yv::Version version,
                                            std::filesystem::path path);
    static InstalledDist legacy_editable(std::string name, yv::Version version,
                                         std::filesystem::path path);

    const Inner& inner() const noexcept { return inner_; }
    Inner& inner() noexcept { return inner_; }

    bool is_registry() const noexcept { return std::holds_alternative<InstalledRegistryDist>(inner_); }
    bool is_direct_url() const noexcept { return std::holds_alternative<InstalledDirectUrlDist>(inner_); }
    bool is_egg_info_file() const noexcept { return std::holds_alternative<InstalledEggInfoFile>(inner_); }
    bool is_egg_info_directory() const noexcept { return std::holds_alternative<InstalledEggInfoDirectory>(inner_); }
    bool is_legacy_editable() const noexcept { return std::holds_alternative<InstalledLegacyEditable>(inner_); }
    bool is_egg_info() const noexcept { return is_egg_info_file() || is_egg_info_directory(); }

    const std::string& name() const noexcept;
    const yv::Version& version() const noexcept;
    const std::filesystem::path& path() const noexcept;
    std::optional<yv::pypi::DirectUrl> direct_url() const;

    /// Каталог `.dist-info` (или пустой путь, если это egg-info / legacy).
    std::optional<std::filesystem::path> dist_info() const;

    /// Чтение Core Metadata (`METADATA` / `PKG-INFO`) с диска.
    std::optional<yv::pypi::CoreMetadata> read_metadata() const;
    std::optional<yv::pypi::CoreMetadata> metadata() const { return read_metadata(); }

    /// Имя инструмента установки из файла `INSTALLER`.
    std::optional<std::string> installer() const;

    /// Признак editable-установки (PEP 660 / direct_url / legacy).
    bool is_editable() const;
    /// Установленный дистрибутив всегда локален для текущего окружения.
    bool is_local() const noexcept { return true; }

    /// Удовлетворяет ли установленный дистрибутив заданному PEP 508 требованию.
    bool satisfies(const yv::Requirement& req) const;
    bool satisfies_name_and_spec(const std::string& req_name,
                                 const std::optional<yv::VersionSpecifiers>& spec) const;

    std::string to_string() const;
    bool operator==(const InstalledDist&) const = default;

private:
    Inner inner_;
};

// ============================================================
// CachedDist — закэшированный (скачанный/собранный) wheel
// ============================================================

enum class CachedDistKind : std::uint8_t {
    Registry,
    DirectUrl,
};

struct CachedRegistryDist {
    std::string name;
    yv::Version version;
    std::filesystem::path path;  // путь к распакованному wheel или .whl
    yv::pypi::Hashes hashes;
    std::optional<yv::cache_info::CacheInfo> cache_info;

    std::string to_string() const;
    bool operator==(const CachedRegistryDist&) const = default;
};

struct CachedDirectUrlDist {
    std::string name;
    yv::Version version;
    std::filesystem::path path;
    std::string url;
    bool editable{false};
    yv::pypi::Hashes hashes;
    std::optional<yv::cache_info::CacheInfo> cache_info;

    std::string to_string() const;
    bool operator==(const CachedDirectUrlDist&) const = default;
};

class CachedDist {
public:
    using Inner = std::variant<CachedRegistryDist, CachedDirectUrlDist>;

    CachedDist() = default;

    /// Конструктор совместимости со старым API (path, kind, cached_at).
    CachedDist(std::string path,
               CachedDistKind kind,
               std::chrono::system_clock::time_point cached_at);

    static CachedDist registry(std::string name, yv::Version version,
                               std::filesystem::path path,
                               yv::pypi::Hashes hashes = {},
                               std::optional<yv::cache_info::CacheInfo> cache_info = std::nullopt);
    static CachedDist direct_url(std::string name, yv::Version version,
                                 std::filesystem::path path,
                                 std::string url,
                                 bool editable = false,
                                 yv::pypi::Hashes hashes = {},
                                 std::optional<yv::cache_info::CacheInfo> cache_info = std::nullopt);

    const Inner& inner() const noexcept { return inner_; }
    Inner& inner() noexcept { return inner_; }

    bool is_registry() const noexcept { return std::holds_alternative<CachedRegistryDist>(inner_); }
    bool is_direct_url() const noexcept { return std::holds_alternative<CachedDirectUrlDist>(inner_); }
    bool is_editable() const noexcept;

    const std::string& name() const noexcept;
    const yv::Version& version() const noexcept;
    const std::filesystem::path& path_value() const noexcept;
    const std::filesystem::path& fs_path() const noexcept { return path_value(); }
    const yv::pypi::Hashes& hashes() const noexcept;
    std::optional<yv::cache_info::CacheInfo> cache_info() const;

    /// Совместимость с legacy CachedDist API.
    const std::string& path() const noexcept;
    CachedDistKind kind() const noexcept { return kind_; }
    bool has_legacy_timestamp() const noexcept { return has_legacy_timestamp_; }
    std::chrono::system_clock::time_point cached_at() const noexcept { return cached_at_; }
    bool is_fresh(std::chrono::seconds max_age = std::chrono::hours(24)) const;

    std::string to_string() const;
    bool operator==(const CachedDist&) const = default;

private:
    Inner inner_;
    std::string legacy_path_;
    CachedDistKind kind_{CachedDistKind::Registry};
    std::chrono::system_clock::time_point cached_at_{};
    bool has_legacy_timestamp_{false};
};

// ============================================================
// ResolvedDist — установленный ИЛИ готовый к установке дистрибутив
// ============================================================

class ResolvedDist {
public:
    using Inner = std::variant<InstalledDist, Dist>;

    ResolvedDist() : inner_(Dist()) {}
    explicit ResolvedDist(InstalledDist inst) : inner_(std::move(inst)) {}
    explicit ResolvedDist(Dist dist) : inner_(std::move(dist)) {}

    bool is_installed() const noexcept { return std::holds_alternative<InstalledDist>(inner_); }
    bool is_installable() const noexcept { return std::holds_alternative<Dist>(inner_); }

    const InstalledDist& as_installed() const { return std::get<InstalledDist>(inner_); }
    InstalledDist& as_installed() { return std::get<InstalledDist>(inner_); }
    const Dist& as_installable() const { return std::get<Dist>(inner_); }
    Dist& as_installable() { return std::get<Dist>(inner_); }

    const Inner& inner() const noexcept { return inner_; }

    bool is_local() const;
    bool is_editable() const;
    std::optional<std::string> name() const;
    std::optional<yv::Version> version() const;
    std::optional<IndexUrl> index() const;
    DistributionId distribution_id(const std::string& package_name = "") const;

    std::string to_string() const;
    bool operator==(const ResolvedDist&) const = default;

private:
    Inner inner_;
};

} // namespace yv::dist
