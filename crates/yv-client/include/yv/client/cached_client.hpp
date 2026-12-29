#pragma once

// yv-client/cached_client.hpp: CachedClient (HTTP-кэш + дедупликация in-flight запросов
// через yv::OnceMap) и высокоуровневый PypiClient (порт uv-client/src/cached_client.rs).

#include "yv/cache.hpp"
#include "yv/client/html.hpp"
#include "yv/client/http_cache.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/distribution_types.hpp"
#include "yv/once_map.hpp"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace yv::client {

// ============================================================
// CachedClient — клиент с дисковым кэшем и in-flight дедупликацией
// ============================================================

class CachedClient {
public:
    CachedClient();
    explicit CachedClient(BaseClient base_client,
                          yv::cache::Cache cache,
                          yv::dist::IndexLocations index_locations = yv::dist::IndexLocations::from_defaults());
    ~CachedClient();

    CachedClient(CachedClient&&) noexcept;
    CachedClient& operator=(CachedClient&&) noexcept;

    // ---- Legacy API (полная совместимость с tests/test_client.cpp) ----

    /// Установить каталог кэша.
    void set_cache_dir(const std::string& dir);

    /// Проверить свежесть записи в памяти/на диске.
    bool is_fresh(const std::string& cache_key,
                  std::chrono::seconds max_age = std::chrono::seconds(300));

    /// Получить значение из кэша (память или диск).
    std::optional<std::string> get_cached(const std::string& cache_key);

    /// Сохранить значение в кэш.
    void set_cached(const std::string& cache_key, const std::string& response);

    /// Получить из кэша (если свежо) либо вызвать переданный fetcher и закэшировать результат.
    std::optional<std::string> fetch_cached(std::function<std::optional<std::string>()> fetcher,
                                            const std::string& cache_key,
                                            std::chrono::seconds max_age = std::chrono::seconds(300));

    /// Очистить кэш в памяти и на диске.
    void clear();

    // ---- Upstream API (порт uv-client/src/cached_client.rs) ----

    /// Загрузить и разобрать Simple API индекс пакета (PEP 691 JSON / PEP 503 HTML)
    /// с HTTP-кэшированием и дедупликацией одновременных запросов.
    std::optional<SimpleDetailJson> simple_index(
        const yv::PackageName& package_name,
        const yv::dist::IndexUrl& index,
        CachePolicy policy = CachePolicy::UseCache,
        const std::map<std::string, std::string>& headers = {});

    /// Загрузить детальные метаданные пакета (PEP 691 JSON / PEP 503 HTML) с PypiSimpleDetail.
    std::optional<SimpleDetailHTML> simple_detail_html(
        const yv::PackageName& package_name,
        const yv::dist::IndexUrl& index,
        CachePolicy policy = CachePolicy::UseCache);

    /// Получить метаданные wheel с кэшированием.
    std::optional<WheelMetadataResult> wheel_metadata(
        const yv::filename::WheelFilename& filename,
        const yv::dist::File& dist,
        const yv::dist::IndexUrl& index,
        CachePolicy policy = CachePolicy::UseCache);

    /// Доступ к нижележащему RegistryClient.
    RegistryClient& registry() noexcept { return *registry_storage_; }
    const RegistryClient& registry() const noexcept { return *registry_storage_; }

    /// Доступ к объекту кэша.
    yv::cache::Cache& cache() noexcept { return registry().cache(); }
    const yv::cache::Cache& cache() const noexcept { return registry().cache(); }

    /// Доступ к базовому HTTP-клиенту.
    BaseClient& base_client() noexcept { return registry().base_client(); }
    const BaseClient& base_client() const noexcept { return registry().base_client(); }

private:
    struct MemoryEntry {
        std::chrono::system_clock::time_point stored_at;
        std::string data;
    };

    std::unique_ptr<RegistryClient> registry_storage_;
    std::string cache_dir_;
    std::unordered_map<std::string, MemoryEntry> memory_cache_;
    // Дедупликация in-flight запросов Simple API (ключ: normalized_url)
    yv::OnceMap<std::string, std::string> in_flight_;

    std::string disk_entry_path(const std::string& cache_key) const;
};

// ============================================================
// PypiClient — высокоуровневый API для PyPI (совместимость + расширение)
// ============================================================

class PypiClient {
public:
    PypiClient();
    explicit PypiClient(std::string index_url);
    ~PypiClient();

    /// Установить URL индекса (по умолчанию https://pypi.org/simple/).
    void set_index_url(std::string url) { index_url_ = std::move(url); }
    const std::string& index_url() const noexcept { return index_url_; }

    /// Установить каталог кэша.
    void set_cache_dir(const std::string& dir);

    /// Получить список доступных версий пакета.
    std::vector<std::string> fetch_package_versions(const std::string& package_name);

    /// Получить список файлов (wheels, sdists) для конкретной версии пакета.
    std::vector<yv::dist::File> fetch_version_files(const std::string& package_name,
                                                    const std::string& version);

    /// Найти подходящий wheel для текущей платформы.
    std::optional<yv::dist::File> find_best_wheel(const std::string& package_name,
                                                  const std::string& version);

    /// Скачать дистрибутив в каталог dest_dir (или в кэш, если dest_dir пуст).
    std::optional<std::string> download_dist(const yv::dist::File& file,
                                             const std::string& dest_dir);

    /// Доступ к CachedClient / RegistryClient.
    CachedClient& cached_client() noexcept { return cached_client_; }
    const CachedClient& cached_client() const noexcept { return cached_client_; }
    RegistryClient& registry() noexcept { return cached_client_.registry(); }
    const RegistryClient& registry() const noexcept { return cached_client_.registry(); }

private:
    CachedClient cached_client_;
    std::string index_url_{"https://pypi.org/simple/"};
};

} // namespace yv::client
