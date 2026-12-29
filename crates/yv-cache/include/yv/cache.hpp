#pragma once

// yv-cache: порт uv-cache 0.14.0 (C++20)
// Управление кэшем: корзины CacheBucket, политики обновления Refresh, ArchiveId,
// WheelCache, ссылки на архивы, удаление/очистка/сборка мусора (Removal).
// Пространство имён: yv::cache

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "yv/cache_info.hpp"
#include "yv/cache_key.hpp"
#include "yv/fastid.hpp"
#include "yv/fs.hpp"

namespace yv::cache {

namespace fs = std::filesystem;

using yv::cache_info::Timestamp;

// ============================================================================
// ArchiveId и Link (паритет с uv-cache/src/archive.rs и lib.rs)
// ============================================================================

/// Уникальный идентификатор архива (распакованного wheel) в кэше.
/// Совместимость с `archive-v0`: строковый идентификатор.
class ArchiveId {
public:
    /// Сгенерировать новый криптостойкий идентификатор (uv_fastid::Id::secure()).
    ArchiveId();

    /// Создать ArchiveId из готовой строки дайджеста.
    static ArchiveId from_digest(std::string digest) {
        return ArchiveId(std::move(digest));
    }

    /// Разобрать из строки (всегда успешно, как FromStr в upstream).
    static ArchiveId from_str(std::string_view s) {
        return ArchiveId(std::string(s));
    }

    const std::string& str() const noexcept { return _id; }
    const fs::path& as_path() const noexcept { return _id_path; }
    operator std::string_view() const noexcept { return _id; }
    operator std::string() const { return _id; }

    bool operator==(const ArchiveId& o) const = default;
    bool operator<(const ArchiveId& o) const noexcept { return _id < o._id; }

private:
    explicit ArchiveId(std::string id);

    std::string _id;
    fs::path _id_path;
};

/// Структура файла ссылки на архив для Windows: `archive-v{version}/{id}`.
struct ArchiveLink {
    ArchiveId id;
    uint8_t version{0};

    static constexpr uint8_t ARCHIVE_VERSION = 0;

    static ArchiveLink create(ArchiveId archive_id) {
        return ArchiveLink{std::move(archive_id), ARCHIVE_VERSION};
    }

    std::string to_string() const;
    static std::optional<ArchiveLink> parse(std::string_view s);

    bool operator==(const ArchiveLink&) const = default;
};

// ============================================================================
// Freshness и Refresh (паритет с uv-cache/src/lib.rs)
// ============================================================================

enum class Freshness {
    Fresh,
    Stale,
    Missing,
};

inline bool is_fresh(Freshness f) noexcept {
    return f == Freshness::Fresh;
}

enum class RefreshKind { None, All, Packages };

/// Политика обновления записей кэша.
struct Refresh {
    RefreshKind kind{RefreshKind::None};
    std::vector<std::string> package_list;
    std::vector<fs::path> paths;
    std::set<std::string> package_set;
    Timestamp timestamp{Timestamp::now()};

    static Refresh none(Timestamp ts = Timestamp::now()) {
        Refresh r;
        r.kind = RefreshKind::None;
        r.timestamp = ts;
        return r;
    }

    static Refresh all(Timestamp ts) {
        Refresh r;
        r.kind = RefreshKind::All;
        r.timestamp = ts;
        return r;
    }

    static Refresh packages(std::vector<std::string> pkgs,
                            std::vector<fs::path> p = {},
                            Timestamp ts = Timestamp::now()) {
        Refresh r;
        r.kind = RefreshKind::Packages;
        r.timestamp = ts;
        for (const auto& pkg : pkgs) {
            r.package_set.insert(pkg);
        }
        r.package_list = std::move(pkgs);
        r.paths = std::move(p);
        return r;
    }

    static Refresh packages(const std::set<std::string>& pkgs,
                            std::vector<fs::path> p,
                            Timestamp ts);

    /// Сформировать политику по аргументам CLI (паритет с Refresh::from_args).
    static Refresh from_args(std::optional<bool> refresh,
                             std::vector<std::string> refresh_package = {});

    /// Объединить две политики (взять максимум по приоритету и timestamp).
    Refresh combine(const Refresh& other) const;

    bool must_revalidate() const noexcept {
        return kind != RefreshKind::None;
    }

    bool is_fresh(const Timestamp& entry_ts) const {
        switch (kind) {
            case RefreshKind::None:
                return true;
            case RefreshKind::All:
            case RefreshKind::Packages:
                return entry_ts >= timestamp;
        }
        return true;
    }

    bool contains_package(std::string_view pkg) const {
        return package_set.contains(std::string(pkg));
    }
};

// ============================================================================
// CacheEntry / CacheShard / ArchiveFiles
// ============================================================================

class CacheShard;

class CacheEntry {
public:
    explicit CacheEntry(fs::path path);
    CacheEntry(const fs::path& dir, const fs::path& file);

    const fs::path& path() const noexcept { return _path; }
    fs::path dir() const;
    CacheShard shard() const;
    CacheEntry with_file(const fs::path& file) const;
    std::string display_path() const { return _path.string(); }

    bool operator==(const CacheEntry& o) const noexcept { return _path == o._path; }

private:
    fs::path _path;
    fs::path _dir;
};

class CacheShard {
public:
    explicit CacheShard(fs::path path) : _path(std::move(path)) {}

    CacheEntry entry(const fs::path& file) const { return CacheEntry(_path, file); }
    CacheShard shard(const fs::path& subdir) const { return CacheShard(_path / subdir); }
    const fs::path& path() const noexcept { return _path; }

private:
    fs::path _path;
};

/// Общие файлы колес, сгруппированные по префиксу дайджеста (паритет с ArchiveFiles).
class ArchiveFiles {
public:
    explicit ArchiveFiles(fs::path root) : _root(std::move(root)) {}

    /// Путь для hex-дайджеста содержимого и статуса исполняемости.
    fs::path file(std::string_view digest) const {
        std::string_view shard = digest.size() >= 2 ? digest.substr(0, 2) : digest;
        return _root / fs::path(std::string(shard)) / fs::path(std::string(digest));
    }

    const fs::path& root() const noexcept { return _root; }

private:
    fs::path _root;
};

// ============================================================================
// CacheBucket (все корзины upstream uv-cache 0.14.0 + совместимые алиасы)
// ============================================================================

enum class CacheBucket {
    Wheels,
    SourceDistributions,
    FlatIndex,
    Git,
    Interpreter,
    Simple,
    Archive,
    ArchiveMetadata,
    Files,
    Builds,
    Environments,
    Python,
    Binaries,
    Osv,
    Http,
    // Совместимые псевдонимы/расширения из предыдущих версий
    BuiltWheels,
    SourceDist,
    Interpreters = Interpreter,
    Audit = Osv,
    Bin = Binaries,
};

std::string_view to_str(CacheBucket b);

/// Все канонические корзины кэша (паритет с CacheBucket::iter()).
const std::vector<CacheBucket>& all_cache_buckets();

// ============================================================================
// WheelCache (паритет с uv-cache/src/wheel.rs)
// ============================================================================

enum class WheelCacheKind {
    Pypi,
    Index,
    Url,
    Path,
    Editable,
    Git,
};

std::string_view wheel_cache_kind_str(WheelCacheKind k);

struct WheelCache {
    WheelCacheKind kind{WheelCacheKind::Pypi};
    std::string key;  // дайджест URL или идентификатор
    std::string sha;  // для Git: SHA коммита

    static WheelCache pypi() { return WheelCache{WheelCacheKind::Pypi}; }
    static WheelCache index(std::string digest) {
        WheelCache w; w.kind = WheelCacheKind::Index; w.key = std::move(digest); return w;
    }
    static WheelCache url(std::string digest) {
        WheelCache w; w.kind = WheelCacheKind::Url; w.key = std::move(digest); return w;
    }
    static WheelCache path(std::string digest) {
        WheelCache w; w.kind = WheelCacheKind::Path; w.key = std::move(digest); return w;
    }
    static WheelCache editable(std::string digest) {
        WheelCache w; w.kind = WheelCacheKind::Editable; w.key = std::move(digest); return w;
    }
    static WheelCache git(std::string digest, std::string commit_sha) {
        WheelCache w; w.kind = WheelCacheKind::Git; w.key = std::move(digest); w.sha = std::move(commit_sha); return w;
    }

    /// Автоматически вычислить дайджест из URL через CanonicalUrl (как upstream).
    static WheelCache from_url(WheelCacheKind k, const std::string& url);
    static WheelCache git_from_url(const std::string& url, const std::string& commit_sha);

    fs::path root() const;
    fs::path wheel_dir(std::string_view package_name) const {
        return root() / fs::path(std::string(package_name));
    }

    bool operator==(const WheelCache&) const = default;
};

// ============================================================================
// CleanReporter, RemovalAccounting, PhysicalBytes, Removal
// ============================================================================

struct CleanReporter {
    virtual ~CleanReporter() = default;
    virtual void on_clean() {}
    virtual void on_complete() {}
};

class NullCleanReporter final : public CleanReporter {};

enum class RemovalAccounting {
    Coarse,
    Fine,
};

enum class PhysicalBytesKind {
    Unavailable,
    Measured,
    LowerBound,
};

struct PhysicalBytes {
    PhysicalBytesKind kind{PhysicalBytesKind::Unavailable};
    uint64_t bytes{0};

    static PhysicalBytes unavailable() { return {PhysicalBytesKind::Unavailable, 0}; }
    static PhysicalBytes measured(uint64_t b) { return {PhysicalBytesKind::Measured, b}; }
    static PhysicalBytes lower_bound(uint64_t b) { return {PhysicalBytesKind::LowerBound, b}; }

    PhysicalBytes combine(const PhysicalBytes& other) const;
    bool operator==(const PhysicalBytes&) const = default;
};

/// Статистика операции удаления из кэша.
struct Removal {
    uint64_t num_files{0};
    uint64_t num_dirs{0};
    uint64_t total_bytes{0};   // обратная совместимость (соответствует coarse_bytes)
    uint64_t coarse_bytes{0};
    PhysicalBytes physical_bytes{PhysicalBytes::unavailable()};

    Removal& operator+=(const Removal& o) {
        num_files += o.num_files;
        num_dirs += o.num_dirs;
        total_bytes += o.total_bytes;
        coarse_bytes += o.coarse_bytes;
        physical_bytes = physical_bytes.combine(o.physical_bytes);
        return *this;
    }
};

// ============================================================================
// CacheCleanup и Cache
// ============================================================================

class Cache;

class CacheCleanup {
public:
    explicit CacheCleanup(Cache cache);
    ~CacheCleanup();

    CacheCleanup(CacheCleanup&&) noexcept;
    CacheCleanup& operator=(CacheCleanup&&) noexcept;
    CacheCleanup(const CacheCleanup&) = delete;
    CacheCleanup& operator=(const CacheCleanup&) = delete;

    const Cache& cache() const noexcept;
    Cache& cache() noexcept;

    /// Очистить кэш целиком (сохраняя .lock и валидный CACHEDIR.TAG при preserve).
    Removal clear(CleanReporter& reporter);

    /// Удалить пакет из кэша по всем корзинам и подчистить осиротевшие архивы.
    Removal remove(std::string_view name, CleanReporter& reporter);

    /// Удалить метаданные архивов, которых больше нет в archive-v0.
    Removal prune_archive_metadata(CleanReporter& reporter);

    /// Удалить файлы content-addressed хранилища без внешних жестких ссылок.
    Removal prune_archive_files(CleanReporter& reporter);

    /// Собрать мусор (dangling корзины, окружения, при ci — распакованные wheel, старые архивы).
    Removal prune(bool ci, CleanReporter& reporter);

private:
    std::unique_ptr<Cache> _cache;
};

class Cache {
public:
    enum class Error : uint8_t {
        Ok = 0,
        Init,
        Absolute,
        Acquire,
        InvalidCacheTag,
    };

    static constexpr uint8_t ARCHIVE_VERSION = 0;

    /// Создать постоянный кэш по указанному корню.
    explicit Cache(fs::path root);

    /// Создать временный кэш во временной директории (удаляется при уничтожении).
    static Cache temp();

    /// Построить кэш по настройкам CLI (--no-cache, --cache-dir / окружение).
    static Cache from_settings(bool no_cache, std::optional<fs::path> cache_dir);

    Cache(Cache&& other) noexcept;
    Cache& operator=(Cache&& other) noexcept;
    Cache(const Cache&) = delete;
    Cache& operator=(const Cache&) = delete;
    ~Cache();

    Cache& with_refresh(Refresh r) {
        _refresh = std::move(r);
        return *this;
    }

    Cache& with_removal_accounting(RemovalAccounting acct);

    const fs::path& root() const noexcept { return _root; }
    const Refresh& refresh() const noexcept { return _refresh; }
    RemovalAccounting removal_accounting() const noexcept { return _removal_accounting; }

    /// Путь корзины кэша.
    fs::path bucket(CacheBucket bucket) const { return _root / fs::path(to_str(bucket)); }

    /// Shard и entry внутри корзины.
    CacheShard shard(CacheBucket bucket, const fs::path& dir) const {
        return CacheShard(this->bucket(bucket) / dir);
    }
    CacheEntry entry(CacheBucket bucket, const fs::path& dir, const fs::path& file) const {
        return CacheEntry(this->bucket(bucket) / dir, file);
    }

    /// Путь архива в archive-v0.
    fs::path archive(const ArchiveId& id) const {
        return bucket(CacheBucket::Archive) / id.as_path();
    }
    fs::path archive_dir(const ArchiveId& id) const { return archive(id); }

    /// Хранилище общих файлов колес (files-v0).
    ArchiveFiles archive_files() const { return ArchiveFiles(bucket(CacheBucket::Files)); }

    /// Создать временную директорию для виртуального окружения или сборки внутри builds-v0.
    yv::fs_util::TempDir venv_dir() const;
    yv::fs_util::TempDir build_dir() const;

    /// Инициализировать структуру кэша (CACHEDIR.TAG, .gitignore, sdists/.gitignore, sdists/.git).
    void init();

    /// Проверить свежесть записи кэша с учётом Refresh.
    Freshness freshness(const CacheEntry& entry,
                        std::optional<std::string_view> package = std::nullopt,
                        std::optional<fs::path> path = std::nullopt) const;

    /// Нужно ли перепроверять пакет / путь / всё согласно Refresh.
    bool must_revalidate_package(std::string_view package) const;
    bool must_revalidate_path(const fs::path& path) const;
    bool must_revalidate() const noexcept { return _refresh.must_revalidate(); }

    /// Перенести временный каталог в archive-v0 и создать ссылку в dest.
    ArchiveId persist(const fs::path& temp_dir, const fs::path& dest);

    /// Перенести каталог под указанным ID (с поддержкой повторного использования при can_reuse).
    ArchiveId persist_with_id(const fs::path& temp_dir,
                              const fs::path& dest,
                              ArchiveId id,
                              const std::function<bool(const fs::path&)>& can_reuse = nullptr);

    /// Создать/прочитать/заменить ссылку на архив.
    void create_link(const ArchiveId& id, const fs::path& dst);
    fs::path resolve_link(const fs::path& link_path) const;
    void write_link(const ArchiveId& id, const fs::path& dst) { create_link(id, dst); }
    fs::path read_link(const fs::path& link_path) const { return resolve_link(link_path); }

    /// Удаление записей и очистка кэша.
    Removal clear(CleanReporter& reporter);
    Removal remove(std::string_view name, CleanReporter& reporter);
    Removal prune(bool ci, CleanReporter& reporter);
    Removal prune_archive_metadata(CleanReporter& reporter);
    Removal prune_archive_files(CleanReporter& reporter);
    Removal remove_path(const fs::path& path);
    Removal size() const;

    /// Подготовить кэш к очистке после проверки CACHEDIR.TAG (если !force).
    std::optional<CacheCleanup> into_cleanup(bool force) const;

    /// Временный ли кэш (--no-cache).
    bool is_temporary() const noexcept { return _temp_dir != nullptr; }

    /// Внутренние помощники (доступны CacheCleanup и removal.cpp).
    std::unordered_map<fs::path, std::vector<fs::path>> find_archive_references() const;
    Removal rm_rf_with_report(const fs::path& path,
                              bool preserve_cache_root,
                              CleanReporter* reporter = nullptr) const;

private:
    friend class CacheCleanup;

    fs::path _root;
    Refresh _refresh;
    std::unique_ptr<yv::fs_util::TempDir> _temp_dir;
    RemovalAccounting _removal_accounting{RemovalAccounting::Coarse};

    void create_base_files() const;
};

/// Рекурсивное удаление файла или каталога без следования симлинкам (совместимость).
Removal rm_rf(const fs::path& path);

/// Каталог кэша по умолчанию (совместимость с upstream Cache::from_settings).
fs::path default_cache_dir();

} // namespace yv::cache

template <>
struct std::hash<yv::cache::ArchiveId> {
    std::size_t operator()(const yv::cache::ArchiveId& id) const noexcept {
        return std::hash<std::string_view>{}(id.str());
    }
};
