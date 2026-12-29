#pragma once

// yv-distribution/database.hpp: DistributionDatabase — координатор скачивания,
// кэширования, проверки хэшей, статических метаданных и сборки дистрибутивов.
// Порт uv-distribution/src/database.rs (C++20, с поддержкой многопоточного prefetch).
// Пространство имён: yv::dist

#include "yv/distribution/error.hpp"
#include "yv/cache.hpp"
#include "yv/cache_info.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/distribution/source_dist.hpp"
#include "yv/distribution/registry_wheel.hpp"
#include "yv/distribution_types.hpp"
#include "yv/errors.hpp"
#include "yv/pypi_types.hpp"
#include "yv/threads.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace yv::dist {

// ============================================================
// WheelMetadata — метаданные дистрибутива, полученные из кэша/сборки
// ============================================================

struct WheelMetadata {
    yv::pypi::CoreMetadata core;
    std::optional<yv::pypi::ResolutionMetadata> resolution;
    std::optional<std::filesystem::path> dist_info_path;
    std::string source_kind{"unknown"};
    bool from_cache{false};
    bool from_static_metadata{false};
    std::vector<std::string> extra_build_requires;
};

// ============================================================
// BuildHooks — хуки интеграции с фронтендом сборки (PEP 517)
// ============================================================

struct MetadataHookInput {
    std::filesystem::path source_root;
    std::string build_backend;
    std::optional<std::string> backend_path;
    std::vector<std::string> build_system_requires;
    ConfigSettings config_settings;
    bool editable{false};
    std::filesystem::path metadata_directory;
};

struct WheelBuildHookInput {
    std::filesystem::path source_root;
    std::string build_backend;
    std::optional<std::string> backend_path;
    std::vector<std::string> build_system_requires;
    ConfigSettings config_settings;
    bool editable{false};
    std::filesystem::path output_dir;
};

struct BuildHooks {
    /// Путь к базовому интерпретатору Python для сборки.
    std::string python_executable{"python3"};

    /// Пользовательские config_settings (--config-settings).
    ConfigSettings config_settings;

    /// Запретить изолированную сборку (--no-build-isolation).
    bool no_build_isolation{false};

    /// Лимит размера лога сборки для диагностики.
    std::size_t log_limit{1024 * 1024};

    /// Хук подготовки метаданных (prepare_metadata_for_build_wheel / editable).
    /// Возвращает каталог с созданным `<name>-<version>.dist-info` или текст ошибки.
    std::function<std::variant<std::filesystem::path, std::string>(const MetadataHookInput&)>
        prepare_metadata;

    /// Хук сборки wheel (build_wheel / build_editable).
    /// Возвращает путь к созданному .whl файлу или текст ошибки.
    std::function<std::variant<std::filesystem::path, std::string>(const WheelBuildHookInput&)>
        build_wheel;
};

// ============================================================
// PrefetchStats — статистика пакетной предзагрузки
// ============================================================

struct PrefetchStats {
    std::size_t total{0};
    std::size_t cached{0};
    std::size_t downloaded{0};
    std::size_t built{0};
    std::size_t failed{0};
    std::uint64_t bytes_downloaded{0};
};

// ============================================================
// DistributionDatabase — центральный координатор дистрибутивов
// ============================================================

class DistributionDatabase {
public:
    DistributionDatabase(yv::client::RegistryClient& client,
                         yv::cache::Cache& cache,
                         std::string_view python_executable = "python3");

    DistributionDatabase(yv::client::RegistryClient& client,
                         yv::cache::Cache& cache,
                         BuildHooks hooks);

    // --- Доступ к подсистемам ---
    yv::client::RegistryClient& client() noexcept { return client_; }
    const yv::client::RegistryClient& client() const noexcept { return client_; }

    yv::cache::Cache& cache() noexcept { return cache_; }
    const yv::cache::Cache& cache() const noexcept { return cache_; }

    SourceDistBuilder& builds() noexcept { return source_builder_; }
    const SourceDistBuilder& builds() const noexcept { return source_builder_; }

    BuiltWheelIndex& wheels() noexcept { return wheel_index_; }
    const BuiltWheelIndex& wheels() const noexcept { return wheel_index_; }

    BuildHooks& hooks() noexcept { return hooks_; }
    const BuildHooks& hooks() const noexcept { return hooks_; }
    void set_hooks(BuildHooks hooks) { hooks_ = std::move(hooks); }
    void set_config_settings(ConfigSettings settings) {
        hooks_.config_settings = std::move(settings);
    }

    /// Установить ограничение по времени загрузки (--exclude-newer).
    void set_exclude_newer(std::optional<ExcludeNewer> exclude_newer) {
        exclude_newer_ = std::move(exclude_newer);
    }
    const std::optional<ExcludeNewer>& exclude_newer() const noexcept {
        return exclude_newer_;
    }

    /// Очистить внутренние in-memory кэши метаданных и файлов.
    void clear_memory_cache();

    // --- Основные операции построения метаданных и wheel ---

    /// Получить метаданные дистрибутива (PEP 658/714 sidecar -> распакованный wheel ->
    /// скачивание+распаковка -> статические метаданные PEP 517/PKG-INFO -> сборка PEP 517).
    std::variant<WheelMetadata, DistError> get_or_build_wheel_metadata(
        const Dist& dist,
        const std::string& package_name,
        HashPolicy hash_policy = HashPolicy::None);

    /// Получить готовый к установке распакованный wheel (LocalWheel) в кэше.
    std::variant<LocalWheel, DistError> get_or_build_wheel(
        const Dist& dist,
        const std::string& package_name,
        HashPolicy hash_policy = HashPolicy::None);

    /// Получить пакет версий/файлов из индексов (Simple API PEP 503/691) и --find-links.
    std::vector<File> fetch_package_versions(
        const yv::PackageName& package_name,
        const IndexLocations& index_locations);

    /// Получить все файлы пакета (совместимость с делегированием в fetch_package_versions).
    std::vector<File> fetch_package_files(
        const yv::PackageName& package_name,
        const IndexLocations& index_locations) {
        return fetch_package_versions(package_name, index_locations);
    }

    /// Получить список локальных путей (скачанных/собранных) для пакетов из индексов.
    std::vector<std::pair<std::string, std::variant<LocalWheel, DistError>>>
    get_or_build_wheels_batch(
        const std::vector<std::pair<Dist, std::string>>& requests,
        HashPolicy hash_policy = HashPolicy::None,
        std::size_t concurrency = 0);

    // --- Совместимость со старым API distribution.hpp ---

    std::optional<Dist> resolve(const std::string& name,
                                const std::optional<std::string>& version_spec);
    std::optional<RegistryBuiltDist> fetch_registry_metadata(
        const std::string& name, const std::string& version, const IndexUrl& index);
    std::optional<DirectUrlBuiltDist> fetch_direct_url_metadata(const std::string& url);
    std::optional<RegistryBuiltWheel> select_best_wheel(
        const RegistryBuiltDist& dist, const std::vector<std::string>& platform_tags);

private:
    /// Построить ключ in-memory кэша метаданных.
    static std::string metadata_cache_key(const Dist& dist, const std::string& package_name);

    /// Восстановить метаданные из распакованного LocalWheel.
    static std::variant<WheelMetadata, DistError> read_metadata_from_local_wheel(
        const LocalWheel& local,
        const std::string& expected_package);

    yv::client::RegistryClient& client_;
    yv::cache::Cache& cache_;
    BuildHooks hooks_;
    SourceDistBuilder source_builder_;
    BuiltWheelIndex wheel_index_;
    std::optional<ExcludeNewer> exclude_newer_;

    mutable std::mutex cache_mutex_;
    std::map<std::string, WheelMetadata> metadata_cache_;
    std::map<std::string, LocalWheel> wheel_cache_;
    mutable std::map<std::pair<std::string, std::string>, RegistryBuiltDist> registry_cache_;
};

} // namespace yv::dist
