#pragma once

// yv-distribution-types: модели индексов пакетов (порт uv-distribution-types::index).
// Пространство имён: yv::dist

#include "yv/redacted.hpp"

#include <compare>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv::dist {

// ============================================================
// IndexUrl — URL индекса пакетов (PyPI, произвольный URL, локальный путь)
// ============================================================

class IndexUrl {
public:
    enum class Scheme : std::uint8_t { Https, Http, File };

    IndexUrl() = default;
    IndexUrl(std::string url, Scheme scheme = Scheme::Https);

    const std::string& url() const noexcept { return url_; }
    Scheme scheme() const noexcept { return scheme_; }
    bool is_file() const noexcept { return scheme_ == Scheme::File; }
    bool is_default_pypi() const;

    /// Очищенное безопасное представление URL без учётных данных.
    yv::DisplaySafeUrl display_safe_url() const;

    /// Канонический вид URL для сравнения и кэша.
    std::string canonical_string() const;

    /// Нормализовать URL индекса (добавить завершающий `/` для иерархических URL).
    IndexUrl normalized() const;

    auto operator<=>(const IndexUrl&) const = default;
    bool operator==(const IndexUrl&) const = default;

    static IndexUrl pypi();
    static IndexUrl from_path(const std::string& path);
    static IndexUrl parse(std::string_view s);

    std::string to_string() const { return url_; }

private:
    std::string url_;
    Scheme scheme_{Scheme::Https};
};

// ============================================================
// IndexName — имя индекса (для pyproject.toml / uv.toml)
// ============================================================

class IndexName {
public:
    IndexName() = default;
    explicit IndexName(std::string name);
    explicit IndexName(std::string_view name);

    const std::string& name() const noexcept { return name_; }
    bool is_empty() const noexcept { return name_.empty(); }
    std::string to_string() const { return name_; }

    auto operator<=>(const IndexName&) const = default;
    bool operator==(const IndexName&) const = default;

    struct Hash {
        std::size_t operator()(const IndexName& n) const noexcept {
            return std::hash<std::string>{}(n.name_);
        }
    };

private:
    std::string name_;
};

// ============================================================
// IndexFormat — формат индекса при публикации/запросе
// ============================================================

enum class IndexFormat : std::uint8_t {
    Simple,
    Html,
};

inline std::string_view index_format_str(IndexFormat f) noexcept {
    switch (f) {
        case IndexFormat::Simple: return "simple";
        case IndexFormat::Html:   return "html";
    }
    return "simple";
}

// ============================================================
// Index — конфигурация одного индекса пакетов
// ============================================================

struct Index {
    std::optional<IndexName> name_value;
    IndexUrl url_value;
    bool explicit_{false};
    bool default_{false};
    bool authenticate{false};
    bool ignore_error_codes_flag{false};
    std::set<std::uint16_t> ignore_error_codes;
    std::optional<IndexUrl> publish_url_value;
    IndexFormat format{IndexFormat::Simple};
    std::optional<std::uint32_t> cache_control_seconds;

    Index() = default;

    Index(IndexUrl url,
          bool explicit_flag,
          bool default_flag,
          bool auth,
          std::optional<IndexUrl> publish_url = std::nullopt,
          IndexFormat fmt = IndexFormat::Simple,
          std::optional<std::uint32_t> cache_control = std::nullopt,
          std::set<std::uint16_t> ignore_codes = {},
          std::optional<IndexName> name = std::nullopt)
        : name_value(std::move(name)),
          url_value(std::move(url)),
          explicit_(explicit_flag),
          default_(default_flag),
          authenticate(auth),
          ignore_error_codes_flag(!ignore_codes.empty()),
          ignore_error_codes(std::move(ignore_codes)),
          publish_url_value(std::move(publish_url)),
          format(fmt),
          cache_control_seconds(cache_control) {}

    const IndexUrl& url() const noexcept { return url_value; }
    bool is_explicit() const noexcept { return explicit_; }
    bool is_default() const noexcept { return default_; }
    const std::optional<IndexName>& name() const noexcept { return name_value; }
    const std::optional<IndexUrl>& publish_url() const noexcept { return publish_url_value; }
    std::optional<std::uint32_t> cache_control() const noexcept { return cache_control_seconds; }

    /// Проверить, следует ли игнорировать HTTP-код ошибки для этого индекса.
    bool ignores_error_code(std::uint16_t status_code) const noexcept {
        return ignore_error_codes.contains(status_code);
    }

    std::string to_string() const { return url_value.to_string(); }

    bool operator==(const Index&) const = default;
};

// ============================================================
// IndexLocations — наборы индексов из конфигурации/CLI
// ============================================================

class IndexLocations {
public:
    IndexLocations() = default;

    IndexLocations(std::optional<Index> default_index,
                   std::vector<Index> extra_indexes,
                   std::vector<IndexUrl> flat_indexes,
                   bool no_index)
        : default_index_(std::move(default_index)),
          extra_indexes_(std::move(extra_indexes)),
          flat_indexes_(std::move(flat_indexes)),
          no_index_(no_index) {}

    static IndexLocations from_defaults();

    const std::optional<Index>& default_index() const noexcept { return default_index_; }
    const std::vector<Index>& extra_indexes() const noexcept { return extra_indexes_; }
    const std::vector<IndexUrl>& flat_indexes() const noexcept { return flat_indexes_; }
    bool no_index() const noexcept { return no_index_; }

    void set_default_index(std::optional<Index> idx) { default_index_ = std::move(idx); }
    void add_extra_index(Index idx) { extra_indexes_.push_back(std::move(idx)); }
    void add_flat_index(IndexUrl url) { flat_indexes_.push_back(std::move(url)); }
    void set_no_index(bool v) noexcept { no_index_ = v; }

    /// Все упорядоченные индексы (с учётом `no_index`, `default_index`, `extra_indexes`).
    std::vector<Index> indexes() const;

    /// Упорядоченные URL индексов (для быстрых проверок).
    std::vector<IndexUrl> index_urls() const;

    bool allows_index(const IndexUrl& url) const;

    /// Генерировать ли хэши при загрузке из индексов.
    bool should_generate_hashes() const noexcept;

    /// Проверить, разрешён ли индекс по имени или URL (для disallow/allow списков).
    std::optional<std::pair<std::string, IndexUrl>> index_by_name(const IndexName& name) const;

    bool operator==(const IndexLocations&) const = default;

private:
    std::optional<Index> default_index_;
    std::vector<Index> extra_indexes_;
    std::vector<IndexUrl> flat_indexes_;
    bool no_index_{false};
};

// ============================================================
// IndexStatusCodeStrategy — стратегия фильтрации пакетов по HTTP-кодам
// ============================================================

enum class IndexStatusCodeStrategy : std::uint8_t {
    /// Прерывать запрос при ошибке статуса (поведение по умолчанию).
    Break,
    /// Игнорировать файл и продолжать с остальными.
    Ignore,
    /// Принудительно вернуть ошибку независимо от конфигурации.
    ForceError,
};

// ============================================================
// IndexMetadata — метаданные проекта в индексе
// ============================================================

struct IndexMetadata {
    IndexUrl index;
    std::string package;

    IndexMetadata() = default;
    IndexMetadata(IndexUrl idx, std::string pkg)
        : index(std::move(idx)), package(std::move(pkg)) {}

    bool operator==(const IndexMetadata&) const = default;
};

// ============================================================
// PipIndex — расширенная конфигурация pip-индекса с фильтрами
// ============================================================

struct PipIndex {
    std::optional<IndexUrl> url_value;
    std::optional<IndexUrl> publish_url_value;
    bool default_{false};
    std::optional<IndexName> name_value;
    std::optional<std::uint32_t> cache_control_seconds;
    IndexFormat format{IndexFormat::Simple};
    std::set<std::uint16_t> ignore_error_codes;
    std::optional<std::map<std::string, std::string>> headers;

    PipIndex() = default;

    static PipIndex from_index(const Index& idx) {
        PipIndex p;
        p.url_value = idx.url();
        p.publish_url_value = idx.publish_url();
        p.default_ = idx.is_default();
        p.name_value = idx.name();
        p.cache_control_seconds = idx.cache_control();
        p.format = idx.format;
        p.ignore_error_codes = idx.ignore_error_codes;
        return p;
    }

    const std::optional<IndexUrl>& url() const noexcept { return url_value; }
    bool is_default() const noexcept { return default_; }
    const std::optional<IndexName>& name() const noexcept { return name_value; }

    bool operator==(const PipIndex&) const = default;
};

} // namespace yv::dist

namespace std {
template <>
struct hash<yv::dist::IndexUrl> {
    std::size_t operator()(const yv::dist::IndexUrl& u) const noexcept {
        return std::hash<std::string>{}(u.url());
    }
};

template <>
struct hash<yv::dist::IndexName> {
    std::size_t operator()(const yv::dist::IndexName& n) const noexcept {
        return yv::dist::IndexName::Hash{}(n);
    }
};
} // namespace std
