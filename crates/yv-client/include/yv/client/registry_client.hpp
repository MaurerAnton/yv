#pragma once

// yv-client/registry_client.hpp: RegistryClient, FlatIndex, FlatIndexClient
// и работу с Simple API PEP 503 / PEP 691 / PEP 658 / PEP 714.

#include "yv/auth.hpp"
#include "yv/cache.hpp"
#include "yv/client/html.hpp"
#include "yv/client/http_cache.hpp"
#include "yv/client/linehaul.hpp"
#include "yv/distribution_filename.hpp"
#include "yv/distribution_types.hpp"
#include "yv/extract.hpp"
#include "yv/fs.hpp"
#include "yv/metadata.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/platform_tags.hpp"
#include "yv/pypi_types.hpp"
#include "yv/redacted.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv::client {

// ============================================================
// Результаты операций RegistryClient
// ============================================================

struct SimpleIndexResponse {
    yv::pypi::ProjectStatus project_status;
    std::vector<yv::pypi::SimpleMetadatum> files;
    std::string base_url;
    bool from_json{false};
};

struct WheelMetadataResult {
    yv::pypi::CoreMetadata core;
    std::optional<yv::pypi::ResolutionMetadata> resolution;
    bool from_sidecar{false};
};

// ============================================================
// RegistryClient — клиент PyPI / приватных индексов
// ============================================================

class RegistryClient {
public:
    RegistryClient();
    explicit RegistryClient(BaseClient base_client,
                            yv::cache::Cache cache,
                            yv::dist::IndexLocations index_locations = yv::dist::IndexLocations::from_defaults());
    ~RegistryClient();

    RegistryClient(const RegistryClient&) = delete;
    RegistryClient& operator=(const RegistryClient&) = delete;
    RegistryClient(RegistryClient&&) noexcept;
    RegistryClient& operator=(RegistryClient&&) noexcept;

    // ---- Конфигурация (полная совместимость со старым API) ----

    /// Установить каталог кэша HTTP-ответов (создаёт Cache по пути).
    void set_cache_dir(const std::string& dir);

    /// Доступ к объекту кэша.
    yv::cache::Cache& cache() noexcept;
    const yv::cache::Cache& cache() const noexcept;

    /// Задать локации индексов.
    void set_index_locations(yv::dist::IndexLocations locations);

    /// Задать аутентификацию (legacy API: Basic user:pass для префикса registry_url).
    void set_auth(const std::string& registry_url,
                  const std::string& username,
                  const std::string& password);

    /// Доступ к транспортному клиенту.
    BaseClient& base_client() noexcept { return *base_client_storage_; }
    const BaseClient& base_client() const noexcept { return *base_client_storage_; }

    /// Политика HTTP-кэша по умолчанию для Simple API.
    void set_cache_policy(CachePolicy policy) noexcept { cache_policy_ = policy; }
    CachePolicy cache_policy() const noexcept { return cache_policy_; }

    /// Задать токен аутентификации (Bearer) для URL.
    void set_bearer_auth(const std::string& registry_url, const std::string& token);

    // ---- Legacy API ----

    /// Загрузить сырой ответ Simple Index для пакета (HTML или JSON).
    std::optional<std::string> fetch_simple_index(const std::string& package_name,
                                                  const std::string& index_url);

    /// Загрузить метаданные конкретной версии через JSON API (`/pypi/<name>/<ver>/json`).
    std::optional<std::string> fetch_package_metadata(const std::string& package_name,
                                                      const std::string& version,
                                                      const std::string& index_url);

    /// Скачать файл по URL в dest_path с атомарной записью и прогрессом.
    std::optional<std::string> download_file(const std::string& url,
                                             const std::string& dest_path,
                                             std::function<void(uint64_t, uint64_t)> progress = {});

    /// Проверить доступность URL.
    bool is_reachable(const std::string& url,
                      std::chrono::seconds timeout = std::chrono::seconds(30));

    // ---- Полный API upstream uv-client ----

    /// Построить URL страницы Simple API для пакета в индексе.
    static std::string simple_url(std::string_view index_url, const yv::PackageName& package_name);

    /// Получить Simple API пакета (PEP 691 JSON или PEP 503 HTML) с кэшированием и ревалидацией.
    std::optional<SimpleIndexResponse> simple_version_info(
        const yv::PackageName& package_name,
        const yv::dist::IndexUrl& index,
        const std::map<std::string, std::string>& headers = {},
        CachePolicy policy = CachePolicy::UseCache);

    /// Получить детали (список файлов) пакета из индекса.
    std::vector<yv::dist::File> simple_detail_files(
        const yv::PackageName& package_name,
        const yv::dist::IndexUrl& index,
        CachePolicy policy = CachePolicy::UseCache);

    /// Загрузить `.metadata` sidecar (PEP 658 / PEP 714) или извлечь метаданные из wheel.
    /// Возвращает сырой текст `METADATA`.
    std::optional<std::string> simple_detail(const yv::PackageName& package_name,
                                             const yv::dist::File& file,
                                             const yv::dist::IndexUrl& index,
                                             CachePolicy policy = CachePolicy::UseCache);

    /// Прочитать и разобрать метаданные файла (sidecar `.metadata` или range-запрос wheel).
    std::optional<WheelMetadataResult> read_metadata(const yv::dist::File& file,
                                                     const yv::dist::IndexUrl& index,
                                                     CachePolicy policy = CachePolicy::UseCache);

    /// Получить метаданные wheel с кэшированием в CacheBucket::Wheels / ArchiveMetadata.
    std::optional<WheelMetadataResult> cached_wheel_metadata(
        const yv::filename::WheelFilename& filename,
        const yv::dist::File& dist,
        const yv::dist::IndexUrl& index,
        CachePolicy policy = CachePolicy::UseCache);

    /// Скачать дистрибутив в каталог кэша с проверкой хэшей SHA-256 и др.
    /// Возвращает путь к скачанному файлу.
    std::optional<std::filesystem::path> download_dist(const yv::dist::File& file,
                                                       const yv::dist::IndexUrl& index,
                                                       std::function<void(uint64_t, uint64_t)> progress = {},
                                                       CachePolicy policy = CachePolicy::UseCache);

    /// Скачать и распаковать архив дистрибутива (wheel/sdist) в dest_dir с проверкой хэшей.
    bool download_and_extract_archive(const yv::dist::File& file,
                                      const yv::dist::IndexUrl& index,
                                      const std::filesystem::path& dest_dir,
                                      std::function<void(uint64_t, uint64_t)> progress = {});

    /// Получить заголовок авторизации для URL (через AuthMiddleware). Может вернуть nullopt.
    std::optional<std::string> authenticate(std::string_view url,
                                            std::optional<std::string_view> username = std::nullopt);

private:
    friend class CachedClient;
    friend class PypiClient;

    std::unique_ptr<BaseClient> base_client_storage_;
    std::unique_ptr<yv::cache::Cache> cache_storage_;
    yv::dist::IndexLocations index_locations_;
    CachePolicy cache_policy_{CachePolicy::UseCache};

    // Legacy Basic-авторизация (registry_prefix -> (username, password))
    std::map<std::string, std::pair<std::string, std::string>, std::less<>> auth_;
    // Legacy in-memory кэш ответов
    std::map<std::string, std::string, std::less<>> response_cache_;

    /// Построить URL `.metadata` sidecar или wheel для файла в индексе.
    std::string resolve_file_url(const yv::dist::File& file, const yv::dist::IndexUrl& index) const;

    /// Применить legacy в Basic-авторизацию к набору заголовков.
    void apply_legacy_auth(const std::string& url, std::map<std::string, std::string>& headers) const;

    /// Загрузить страницу Simple API с учётом HTTP-кэша, ETag/304 и Retry.
    std::optional<HttpResponse> fetch_simple_page(const std::string& url,
                                                  const std::map<std::string, std::string>& extra_headers,
                                                  CachePolicy policy);
};

// ============================================================
// FlatIndex — индекс из `--find-links` и `--no-index` (порт uv-client/src/flat_index.rs)
// ============================================================

struct FlatIndexEntry {
    std::string filename;
    std::string url;
    yv::dist::IndexUrl index;
    std::uint64_t size{0};
    std::optional<yv::pypi::Hashes> hashes;
    std::optional<yv::VersionSpecifiers> requires_python;
    bool yanked{false};
};

class FlatIndex {
public:
    FlatIndex() = default;

    /// Разобрать HTML-страницу PEP 503 simple index (href -> имя пакета).
    static FlatIndex parse(std::string_view html);

    /// Получить все пары (имя, url) из индекса (совместимость).
    const std::vector<std::pair<std::string, std::string>>& packages() const noexcept {
        return packages_;
    }

    /// Найти URL пакета по нормализованному имени (совместимость).
    std::vector<std::string> find_package_urls(const std::string& package_name) const;

    /// Все записи flat index.
    const std::vector<FlatIndexEntry>& entries() const noexcept { return entries_; }

    /// Добавить запись из `--find-links`.
    void add_entry(FlatIndexEntry entry);

    /// Расширить индекс другим индексом.
    void extend(const FlatIndex& other);

    /// Найти все записи для пакета (по имени дистрибутива wheel/sdist).
    std::vector<const FlatIndexEntry*> find_package_entries(const yv::PackageName& package_name) const;

    bool is_empty() const noexcept { return packages_.empty() && entries_.empty(); }
    bool was_offline() const noexcept { return offline_; }
    void mark_offline() noexcept { offline_ = true; }

    /// Размер индекса (число записей).
    std::size_t len() const noexcept { return std::max(packages_.size(), entries_.size()); }

private:
    std::vector<std::pair<std::string, std::string>> packages_;  // (name, url) для parse()
    std::vector<FlatIndexEntry> entries_;
    bool offline_{false};
};

// ============================================================
// FlatIndexClient — загрузчик `--find-links` (локальные каталоги, HTML и HTTP)
// ============================================================

class FlatIndexClient {
public:
    explicit FlatIndexClient(BaseClient& base_client, yv::cache::Cache& cache);

    /// Загрузить все `--find-links` из локаций индексов.
    FlatIndex fetch_all(const yv::dist::IndexLocations& index_locations);

    /// Загрузить один источник `--find-links` (каталог, файл, file://, http(s)://).
    FlatIndex fetch(const yv::dist::IndexUrl& location);

    /// Разобрать локальный каталог с дистрибутивами.
    static std::optional<FlatIndex> fetch_directory(const std::filesystem::path& dir);

    /// Разобрать локальную HTML-страницу (или JSON PEP 691).
    static std::optional<FlatIndex> fetch_local_file(const std::filesystem::path& path,
                                                     std::string_view base_url = {});

    /// Разобрать HTML-страницу или JSON PEP 691 в записи FlatIndex.
    static FlatIndex parse_page(std::string_view content,
                                std::string_view base_url,
                                bool is_json = false);

private:
    BaseClient& base_client_;
    yv::cache::Cache& cache_;
};

} // namespace yv::client
