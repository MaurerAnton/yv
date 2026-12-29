#pragma once

// yv-distribution/registry_wheel.hpp: индекс собранных и распакованных wheel-архивов
// (порт uv-distribution/src/lib.rs — BuiltWheels и Archive-кэш).
// Пространство имён: yv::dist

#include "yv/distribution/error.hpp"
#include "yv/cache.hpp"
#include "yv/cache_info.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/distribution_filename.hpp"
#include "yv/distribution_types.hpp"
#include "yv/pypi_types.hpp"

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::dist {

// ============================================================
// LocalWheel — локальный wheel в кэше (распакованный или .whl файл)
// ============================================================

struct LocalWheel {
    /// Каталог распакованного wheel в archive-v0 (или путь к .whl, если не распакован).
    std::filesystem::path target;
    /// Путь к исходному .whl файлу (если он сохраняется на диске).
    std::optional<std::filesystem::path> wheel_file;
    /// Имя файла wheel (PEP 427).
    std::string filename;
    /// Разобранное имя файла wheel (если валидно).
    std::optional<yv::filename::WheelFilename> parsed_filename;
    /// Хэши скачанного/собранного дистрибутива.
    yv::pypi::Hashes hashes;
    /// Информация о свежести кэша.
    std::optional<yv::cache_info::CacheInfo> cache_info;
    /// Был ли wheel признан свежим без повторной распаковки.
    bool from_cache{false};
    /// Время последнего изменения в кэше.
    std::chrono::system_clock::time_point modified{};

    /// Нормализованное имя пакета из filename (если возможно).
    std::optional<yv::PackageName> package_name() const;

    /// Версия пакета из filename (если возможно).
    std::optional<yv::Version> version() const;

    bool operator==(const LocalWheel&) const = default;
};

// ============================================================
// CachedWheelMetadata — результат поиска метаданных в кэше
// ============================================================

struct CachedWheelMetadata {
    yv::pypi::CoreMetadata core;
    std::optional<yv::pypi::ResolutionMetadata> resolution;
    /// Источник: "sidecar", "unpacked", "archive"
    std::string source;
    std::optional<std::filesystem::path> dist_info_path;
    bool from_cache{true};
};

// ============================================================
// BuiltWheelIndex — кэш собранных/распакованных wheel-архивов
// ============================================================

class BuiltWheelIndex {
public:
    BuiltWheelIndex(yv::cache::Cache& cache, yv::client::RegistryClient& client);

    /// Построить WheelCache и путь ссылки для конкретного wheel-дистрибутива.
    static yv::cache::WheelCache wheel_cache(
        const BuiltDist& dist,
        const std::string& package_name,
        const std::filesystem::path& cache_root);

    /// Построить ключ каталога wheel-кэша в виде относительного пути внутри CacheBucket::Wheels.
    static std::filesystem::path wheel_cache_dir(
        const BuiltDist& dist,
        const std::string& package_name);

    /// Проверить наличие уже распакованного wheel в кэше по BuiltDist.
    /// Если `check_freshness` и дистрибутив локальный, проверяет CacheInfo.
    std::optional<LocalWheel> find_built_wheel(
        const BuiltDist& dist,
        const std::string& package_name,
        bool check_freshness = true) const;

    /// Проверить наличие распакованного wheel по имени файла в каталоге кэша.
    std::optional<LocalWheel> find_by_filename(
        const yv::cache::WheelCache& cache_bucket,
        const std::string& package_name,
        const std::string& wheel_filename) const;

    /// Скачать wheel из реестра, проверить хэши по HashPolicy, распаковать в archive-v0
    /// и создать ссылку в CacheBucket::Wheels.
    std::variant<LocalWheel, DistError> download_and_unpack_registry_wheel(
        const RegistryBuiltWheel& wheel,
        const std::string& package_name,
        HashPolicy hash_policy);

    /// Скачать wheel по прямому URL, проверить хэши и распаковать в кэш.
    std::variant<LocalWheel, DistError> download_and_unpack_direct_wheel(
        const DirectUrlBuiltDist& wheel,
        const std::string& package_name,
        HashPolicy hash_policy);

    /// Распаковать локальный .whl файл (PathBuiltDist / собранный sdist) в archive-v0
    /// и создать ссылку в CacheBucket::Wheels.
    std::variant<LocalWheel, DistError> unpack_local_wheel(
        const std::filesystem::path& wheel_path,
        const std::string& wheel_filename,
        const std::string& package_name,
        const yv::cache::WheelCache& cache_bucket,
        const std::optional<yv::cache_info::CacheInfo>& cache_info,
        HashPolicy hash_policy);

    /// Проверить хэши файла согласно политике.
    static std::optional<DistError> verify_hashes(
        const std::filesystem::path& file_path,
        const yv::pypi::Hashes& expected,
        HashPolicy policy);

    /// Извлечь метаданные из распакованного wheel (или .whl архива) с валидацией.
    static std::variant<yv::pypi::CoreMetadata, DistError> extract_wheel_core_metadata(
        const LocalWheel& local);

    /// Попытаться прочитать метаданные из кэша ArchiveMetadata / распакованного wheel.
    std::optional<CachedWheelMetadata> find_cached_metadata(
        const BuiltDist& dist,
        const std::string& package_name) const;

    yv::cache::Cache& cache() noexcept { return cache_; }
    const yv::cache::Cache& cache() const noexcept { return cache_; }

private:
    /// Общий шаг распаковки .whl и публикации в archive-v0 + ссылка WheelCache.
    std::variant<LocalWheel, DistError> unpack_into_cache(
        const std::filesystem::path& wheel_file,
        const std::string& wheel_filename,
        const std::string& package_name,
        const yv::cache::WheelCache& bucket,
        const std::optional<yv::cache_info::CacheInfo>& cache_info,
        const yv::pypi::Hashes& hashes);

    yv::cache::Cache& cache_;
    yv::client::RegistryClient& client_;
};

} // namespace yv::dist
