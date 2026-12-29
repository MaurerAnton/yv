#pragma once

// yv-client/http_cache.hpp: HTTP-кэш ответов с поддержкой RFC 9111
// (ETag, Last-Modified, Cache-Control, Expires, 304 Not Modified, CachePolicy)
// и кэш частичных диапазонов байт (HttpCacheRangeCache для .metadata / Range-запросов).

#include "yv/cache.hpp"
#include "yv/redacted.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::client {

// ============================================================
// CachePolicy (порт uv-client/src/cached_client.rs::CacheControl)
// ============================================================

/// Политика использования HTTP-кэша для конкретного запроса.
enum class CachePolicy : uint8_t {
    /// Использовать кэш; при устаревании делать условную ревалидацию.
    UseCache,
    /// Игнорировать свежесть и всегда обновлять (условный запрос с ETag/Last-Modified).
    UseCacheAndRefresh,
    /// Не использовать кэш (только сеть, без сохранения).
    NoCache,
    /// Офлайн: использовать только кэшированную запись, даже если истёк срок.
    Offline,
};

/// Строковое представление CachePolicy (для логов и диагностики).
std::string_view cache_policy_str(CachePolicy policy) noexcept;

// ============================================================
// HttpCacheEntry — одна закэшированная HTTP-запись
// ============================================================

struct HttpCacheEntry {
    std::string url;
    int status_code{200};
    std::string content_type;
    std::string etag;
    std::string last_modified;
    std::string cache_control;
    std::map<std::string, std::string> headers;  // ключи в нижнем регистре
    std::string body;

    /// Время сохранения в кэш (UTC).
    std::chrono::system_clock::time_point cached_at{};

    /// Явный TTL в секундах (std::nullopt — без явного TTL, управляется Cache-Control / Expires).
    std::optional<int64_t> ttl_seconds;

    /// Сведения о частичном диапазоне (Range 206).
    bool is_partial{false};
    std::optional<uint64_t> range_start;
    std::optional<uint64_t> range_end;
    std::optional<uint64_t> total_size;

    /// Проверить, является ли запись свежей в момент `now`.
    bool is_fresh(std::chrono::system_clock::time_point now = std::chrono::system_clock::now()) const;

    /// Эффективный максимальный возраст (в секундах) из поля ttl_seconds, Cache-Control или Expires.
    std::optional<int64_t> effective_max_age_seconds() const;

    /// Получить значение заголовка без учёта регистра.
    std::optional<std::string> header(std::string_view name) const;

    /// Сериализовать в текстовый формат YVHTTP1.
    std::string serialize() const;

    /// Десериализовать из YVHTTP1.
    static std::optional<HttpCacheEntry> deserialize(std::string_view data);
};

// ============================================================
// Разбор HTTP-заголовков кэширования
// ============================================================

/// Разобрать директиву max-age из Cache-Control. Возвращает секунды или std::nullopt.
std::optional<int64_t> parse_cache_control_max_age(std::string_view cache_control);

/// Проверить наличие директивы no-store / no-cache в Cache-Control.
bool cache_control_has_no_store(std::string_view cache_control) noexcept;
bool cache_control_has_no_cache(std::string_view cache_control) noexcept;

/// Разобрать заголовок Content-Range вида "bytes 0-1023/4096".
struct ContentRange {
    std::optional<uint64_t> start;
    std::optional<uint64_t> end;
    std::optional<uint64_t> total;  // nullopt, если "*"
};

std::optional<ContentRange> parse_content_range(std::string_view value);

/// Вычислить TTL по заголовкам ответа (Cache-Control: max-age / Expires).
/// Возвращает nullopt, если заголовки не задают TTL.
std::optional<std::chrono::seconds> compute_ttl_from_headers(
    const std::map<std::string, std::string>& headers,
    std::chrono::system_clock::time_point now = std::chrono::system_clock::now());

// ============================================================
// HttpCache — дисковый HTTP-кэш в корзине CacheBucket
// ============================================================

class HttpCache {
public:
    explicit HttpCache(yv::cache::Cache& cache,
                       yv::cache::CacheBucket bucket = yv::cache::CacheBucket::Simple);

    /// Конструктор от корня каталога (совместимость).
    explicit HttpCache(const std::filesystem::path& root);

    const std::filesystem::path& root() const noexcept { return root_; }
    yv::cache::CacheBucket bucket() const noexcept { return bucket_; }

    /// Путь к файлу кэша для заданного URL.
    std::filesystem::path entry_path(std::string_view url) const;

    /// Загрузить запись для URL (свежую или устаревшую).
    std::optional<HttpCacheEntry> load(std::string_view url) const;

    /// Загрузить запись, если она присутствует и свежа согласно TTL.
    std::optional<HttpCacheEntry> load_fresh(
        std::string_view url,
        std::chrono::system_clock::time_point now = std::chrono::system_clock::now()) const;

    /// Сохранить запись атомарно (tmp-файл + rename).
    bool store(const HttpCacheEntry& entry) const;

    /// Удалить запись для URL.
    void remove(std::string_view url) const;

    /// Определить, можно ли обслужить запрос из кэша без обращения к сети.
    bool could_use_cache(CachePolicy policy,
                         std::string_view url,
                         std::chrono::system_clock::time_point now =
                             std::chrono::system_clock::now()) const;

    /// Построить условные заголовки (If-None-Match / If-Modified-Since) на основе кэша.
    std::map<std::string, std::string> conditional_headers(
        CachePolicy policy,
        std::string_view url,
        std::chrono::system_clock::time_point now = std::chrono::system_clock::now()) const;

    /// Построить HttpCacheEntry из ответа сервера (учитывая Cache-Control и Expires).
    static HttpCacheEntry make_entry_from_response(
        std::string_view url,
        int status_code,
        const std::map<std::string, std::string>& response_headers,
        std::string body,
        std::chrono::system_clock::time_point now = std::chrono::system_clock::now());

    /// Обновить старую запись после ответа 304 Not Modified.
    static HttpCacheEntry apply_not_modified(
        const HttpCacheEntry& old_entry,
        const std::map<std::string, std::string>& response_headers,
        std::chrono::system_clock::time_point now = std::chrono::system_clock::now());

private:
    std::filesystem::path root_;
    yv::cache::CacheBucket bucket_{yv::cache::CacheBucket::Simple};
};

// ============================================================
// HttpCacheRangeCache — кэш частичных диапазонов байт (.metadata, Range 206)
// ============================================================

class HttpCacheRangeCache {
public:
    explicit HttpCacheRangeCache(yv::cache::Cache& cache);
    explicit HttpCacheRangeCache(const std::filesystem::path& root);

    const std::filesystem::path& root() const noexcept { return root_; }

    /// Путь к файлу частичного диапазона.
    std::filesystem::path range_path(std::string_view url,
                                     uint64_t start,
                                     uint64_t end) const;

    /// Сохранить частичный диапазон.
    bool store(std::string_view url,
               uint64_t start,
               uint64_t end,
               std::string body,
               std::string_view content_type = {},
               std::string_view etag = {},
               std::optional<uint64_t> total_size = std::nullopt);

    /// Загрузить частичный диапазон (если есть и не просрочен; для Offline допускает stale).
    std::optional<HttpCacheEntry> load(std::string_view url,
                                       uint64_t start,
                                       uint64_t end,
                                       CachePolicy policy = CachePolicy::UseCache) const;

    /// Проверить наличие диапазона в кэше.
    bool contains(std::string_view url, uint64_t start, uint64_t end) const;

    /// Удалить все кэшированные диапазоны для URL (или очистить весь кэш диапазонов).
    void clear();

private:
    std::filesystem::path root_;
};

} // namespace yv::client
