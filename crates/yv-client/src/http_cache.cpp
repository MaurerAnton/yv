// yv-client/http_cache.cpp: реализация RFC 9111 HTTP-кэша и кэша диапазонов.

#include "yv/client/http_cache.hpp"
#include "yv/client/retry.hpp"
#include "yv/cache_key.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace yv::client {

namespace fs = std::filesystem;

namespace {

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string_view trim_sv(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

/// Разбить заголовок на директивы (разделитель — запятая вне кавычек).
std::vector<std::string_view> split_directives(std::string_view s) {
    std::vector<std::string_view> out;
    bool in_quotes = false;
    std::size_t start = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '"' && (i == 0 || s[i - 1] != '\\')) {
            in_quotes = !in_quotes;
        } else if (s[i] == ',' && !in_quotes) {
            out.push_back(trim_sv(s.substr(start, i - start)));
            start = i + 1;
        }
    }
    if (start <= s.size()) {
        auto tail = trim_sv(s.substr(start));
        if (!tail.empty()) out.push_back(tail);
    }
    return out;
}

void atomic_write_text(const fs::path& path, std::string_view content) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return;
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!out) return;
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
    }
}

// Разделитель заголовков и тела в сериализованной записи.
std::string make_marker() {
    std::string m = "YVHDR_";
    m.push_back('\x01');
    m.push_back('\x02');
    m += "_END\n";
    return m;
}

} // namespace

std::string_view cache_policy_str(CachePolicy policy) noexcept {
    switch (policy) {
        case CachePolicy::UseCache:           return "use_cache";
        case CachePolicy::UseCacheAndRefresh: return "use_cache_and_refresh";
        case CachePolicy::NoCache:            return "no_cache";
        case CachePolicy::Offline:            return "offline";
    }
    return "use_cache";
}

// ============================================================
// Разбор Cache-Control / Content-Range / Expires
// ============================================================

std::optional<int64_t> parse_cache_control_max_age(std::string_view cache_control) {
    for (auto dir : split_directives(cache_control)) {
        auto eq = dir.find('=');
        std::string name = to_lower_ascii(eq == std::string_view::npos ? dir : dir.substr(0, eq));
        if (name == "max-age" && eq != std::string_view::npos) {
            std::string_view val = trim_sv(dir.substr(eq + 1));
            if (val.size() >= 2 && val.front() == '"' && val.back() == '"') {
                val = val.substr(1, val.size() - 2);
            }
            if (!val.empty() && std::all_of(val.begin(), val.end(), [](unsigned char c) {
                    return std::isdigit(c);
                })) {
                try {
                    unsigned long long secs = std::stoull(std::string(val));
                    if (secs > 31536000ULL * 10ULL) secs = 31536000ULL * 10ULL;
                    return static_cast<int64_t>(secs);
                } catch (...) {}
            }
        }
    }
    return std::nullopt;
}

bool cache_control_has_no_store(std::string_view cache_control) noexcept {
    for (auto dir : split_directives(cache_control)) {
        if (to_lower_ascii(dir) == "no-store") return true;
    }
    return false;
}

bool cache_control_has_no_cache(std::string_view cache_control) noexcept {
    for (auto dir : split_directives(cache_control)) {
        auto name = to_lower_ascii(dir.substr(0, dir.find('=')));
        if (name == "no-cache") return true;
    }
    return false;
}

std::optional<ContentRange> parse_content_range(std::string_view value) {
    // Ожидается "bytes <start>-<end>/<total|*>"
    std::string_view s = trim_sv(value);
    if (s.size() < 6) return std::nullopt;
    // Пропускаем единицу измерения до пробела
    auto sp = s.find(' ');
    if (sp == std::string_view::npos) return std::nullopt;
    std::string_view rest = trim_sv(s.substr(sp + 1));

    auto slash = rest.find('/');
    if (slash == std::string_view::npos) return std::nullopt;
    std::string_view range_part = rest.substr(0, slash);
    std::string_view total_part = trim_sv(rest.substr(slash + 1));

    auto dash = range_part.find('-');
    if (dash == std::string_view::npos) return std::nullopt;

    ContentRange out;
    try {
        std::string st = std::string(trim_sv(range_part.substr(0, dash)));
        std::string en = std::string(trim_sv(range_part.substr(dash + 1)));
        if (!st.empty()) out.start = std::stoull(st);
        if (!en.empty()) out.end = std::stoull(en);
        if (total_part != "*" && !total_part.empty()) {
            out.total = std::stoull(std::string(total_part));
        }
    } catch (...) {
        return std::nullopt;
    }
    return out;
}

std::optional<std::chrono::seconds> compute_ttl_from_headers(
    const std::map<std::string, std::string>& headers,
    std::chrono::system_clock::time_point now) {
    std::string cc;
    std::string expires;
    for (const auto& [k, v] : headers) {
        std::string lk = to_lower_ascii(k);
        if (lk == "cache-control") cc = v;
        else if (lk == "expires") expires = v;
    }
    if (!cc.empty()) {
        if (cache_control_has_no_store(cc) || cache_control_has_no_cache(cc)) {
            return std::chrono::seconds(0);
        }
        if (auto max_age = parse_cache_control_max_age(cc)) {
            return std::chrono::seconds(std::max<int64_t>(0, *max_age));
        }
    }
    if (!expires.empty()) {
        if (auto exp = parse_http_date(expires)) {
            if (*exp <= now) return std::chrono::seconds(0);
            return std::chrono::duration_cast<std::chrono::seconds>(*exp - now);
        }
    }
    return std::nullopt;
}

// ============================================================
// HttpCacheEntry
// ============================================================

std::optional<std::string> HttpCacheEntry::header(std::string_view name) const {
    std::string lname = to_lower_ascii(name);
    for (const auto& [k, v] : headers) {
        if (to_lower_ascii(k) == lname) return v;
    }
    return std::nullopt;
}

std::optional<int64_t> HttpCacheEntry::effective_max_age_seconds() const {
    if (ttl_seconds.has_value()) return ttl_seconds;
    if (!cache_control.empty()) {
        if (cache_control_has_no_store(cache_control) || cache_control_has_no_cache(cache_control)) {
            return 0;
        }
        if (auto ma = parse_cache_control_max_age(cache_control)) return ma;
    }
    if (auto exp = header("expires")) {
        if (auto dt = parse_http_date(*exp)) {
            auto diff = std::chrono::duration_cast<std::chrono::seconds>(*dt - cached_at);
            return std::max<int64_t>(0, diff.count());
        }
    }
    // Если нет ни Cache-Control, ни Expires, ни ttl_seconds — считаем кэш устаревшим.
    return std::nullopt;
}

bool HttpCacheEntry::is_fresh(std::chrono::system_clock::time_point now) const {
    auto max_age = effective_max_age_seconds();
    if (!max_age.has_value()) return false;
    if (*max_age <= 0) return false;
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - cached_at).count();
    return elapsed < *max_age;
}

std::string HttpCacheEntry::serialize() const {
    std::ostringstream oss;
    oss << "YVHTTP1\n";
    oss << "url=" << url << "\n";
    oss << "status=" << status_code << "\n";
    oss << "content_type=" << content_type << "\n";
    oss << "etag=" << etag << "\n";
    oss << "last_modified=" << last_modified << "\n";
    oss << "cache_control=" << cache_control << "\n";
    auto ct = std::chrono::system_clock::to_time_t(cached_at);
    oss << "cached_at=" << static_cast<long long>(ct) << "\n";
    if (ttl_seconds.has_value()) {
        oss << "ttl=" << *ttl_seconds << "\n";
    }
    if (is_partial) {
        oss << "partial=1\n";
        if (range_start) oss << "range_start=" << *range_start << "\n";
        if (range_end) oss << "range_end=" << *range_end << "\n";
        if (total_size) oss << "total_size=" << *total_size << "\n";
    }
    for (const auto& [k, v] : headers) {
        std::string lk = to_lower_ascii(k);
        if (lk == "content-type" || lk == "etag" || lk == "last-modified" ||
            lk == "cache-control" || lk == "expires" || lk == "content-range") {
            continue;  // уже сохранены выше или пересчитываются
        }
        // Значения заголовков не должны содержать переводов строк
        if (v.find('\n') != std::string::npos || v.find('\r') != std::string::npos) continue;
        oss << "hdr." << k << "=" << v << "\n";
    }
    oss << make_marker();
    oss.write(body.data(), static_cast<std::streamsize>(body.size()));
    return oss.str();
}

std::optional<HttpCacheEntry> HttpCacheEntry::deserialize(std::string_view data) {
    constexpr std::string_view prefix = "YVHTTP1\n";
    if (!data.starts_with(prefix)) return std::nullopt;
    std::size_t pos = prefix.size();

    HttpCacheEntry entry;
    std::string marker = make_marker();
    std::size_t marker_pos = std::string_view::npos;

    while (pos < data.size()) {
        if (data.substr(pos).starts_with(marker)) {
            marker_pos = pos + marker.size();
            break;
        }
        auto nl = data.find('\n', pos);
        if (nl == std::string_view::npos) return std::nullopt;
        std::string_view line = data.substr(pos, nl - pos);
        pos = nl + 1;

        auto eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        std::string_view key = line.substr(0, eq);
        std::string_view val = line.substr(eq + 1);

        try {
            if (key == "url") entry.url = std::string(val);
            else if (key == "status") entry.status_code = std::stoi(std::string(val));
            else if (key == "content_type") entry.content_type = std::string(val);
            else if (key == "etag") entry.etag = std::string(val);
            else if (key == "last_modified") entry.last_modified = std::string(val);
            else if (key == "cache_control") entry.cache_control = std::string(val);
            else if (key == "cached_at") {
                std::time_t t = static_cast<std::time_t>(std::stoll(std::string(val)));
                entry.cached_at = std::chrono::system_clock::from_time_t(t);
            } else if (key == "ttl") {
                entry.ttl_seconds = std::stoll(std::string(val));
            } else if (key == "partial") {
                entry.is_partial = (val == "1");
            } else if (key == "range_start") {
                entry.range_start = std::stoull(std::string(val));
            } else if (key == "range_end") {
                entry.range_end = std::stoull(std::string(val));
            } else if (key == "total_size") {
                entry.total_size = std::stoull(std::string(val));
            } else if (key.starts_with("hdr.")) {
                entry.headers[std::string(key.substr(4))] = std::string(val);
            }
        } catch (...) {
            // Пропускаем некорректное поле
        }
    }

    if (marker_pos == std::string_view::npos) return std::nullopt;
    entry.body = std::string(data.substr(marker_pos));
    return entry;
}

// ============================================================
// HttpCache
// ============================================================

HttpCache::HttpCache(yv::cache::Cache& cache, yv::cache::CacheBucket bucket)
    : root_(cache.bucket(bucket)), bucket_(bucket) {}

HttpCache::HttpCache(const fs::path& root)
    : root_(root), bucket_(yv::cache::CacheBucket::Simple) {}

fs::path HttpCache::entry_path(std::string_view url) const {
    // Стабильный ключ через CanonicalUrl (нормализация схемы/хоста/завершающего слэша)
    std::string key;
    try {
        yv::cache_key::CanonicalUrl canonical{url};
        key = yv::cache_key::cache_digest(canonical);
    } catch (...) {
        key = yv::cache_key::cache_digest(url);
    }
    std::string_view shard = key.size() >= 2 ? std::string_view(key).substr(0, 2) : std::string_view(key);
    return root_ / "http-v1" / fs::path(std::string(shard)) / fs::path(key);
}

std::optional<HttpCacheEntry> HttpCache::load(std::string_view url) const {
    fs::path p = entry_path(url);
    std::error_code ec;
    if (!fs::exists(p, ec) || ec) return std::nullopt;
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return HttpCacheEntry::deserialize(content);
}

std::optional<HttpCacheEntry> HttpCache::load_fresh(std::string_view url,
                                                    std::chrono::system_clock::time_point now) const {
    auto entry = load(url);
    if (!entry) return std::nullopt;
    if (!entry->is_fresh(now)) return std::nullopt;
    return entry;
}

bool HttpCache::store(const HttpCacheEntry& entry) const {
    if (entry.url.empty()) return false;
    if (!entry.cache_control.empty() && cache_control_has_no_store(entry.cache_control)) {
        return false;
    }
    fs::path p = entry_path(entry.url);
    atomic_write_text(p, entry.serialize());
    return true;
}

void HttpCache::remove(std::string_view url) const {
    std::error_code ec;
    fs::remove(entry_path(url), ec);
}

bool HttpCache::could_use_cache(CachePolicy policy,
                                std::string_view url,
                                std::chrono::system_clock::time_point now) const {
    if (policy == CachePolicy::NoCache) return false;
    auto entry = load(url);
    if (!entry) return false;
    if (policy == CachePolicy::Offline) return true;
    if (policy == CachePolicy::UseCacheAndRefresh) return false;
    return entry->is_fresh(now);
}

std::map<std::string, std::string> HttpCache::conditional_headers(
    CachePolicy policy,
    std::string_view url,
    std::chrono::system_clock::time_point now) const {
    std::map<std::string, std::string> out;
    if (policy == CachePolicy::NoCache || policy == CachePolicy::Offline) return out;
    auto entry = load(url);
    if (!entry) return out;
    if (policy == CachePolicy::UseCache && entry->is_fresh(now)) {
        // Запись свежая — условные заголовки не нужны (но if-none-match безопасен)
        if (!entry->etag.empty()) out["If-None-Match"] = entry->etag;
        if (!entry->last_modified.empty()) out["If-Modified-Since"] = entry->last_modified;
        return out;
    }
    if (!entry->etag.empty()) out["If-None-Match"] = entry->etag;
    if (!entry->last_modified.empty()) out["If-Modified-Since"] = entry->last_modified;
    return out;
}

HttpCacheEntry HttpCache::make_entry_from_response(
    std::string_view url,
    int status_code,
    const std::map<std::string, std::string>& response_headers,
    std::string body,
    std::chrono::system_clock::time_point now) {
    HttpCacheEntry entry;
    entry.url = std::string(url);
    entry.status_code = status_code;
    entry.body = std::move(body);
    entry.cached_at = now;
    for (const auto& [k, v] : response_headers) {
        std::string lk = to_lower_ascii(k);
        entry.headers[lk] = v;
        if (lk == "content-type") entry.content_type = v;
        else if (lk == "etag") entry.etag = v;
        else if (lk == "last-modified") entry.last_modified = v;
        else if (lk == "cache-control") entry.cache_control = v;
    }
    if (auto ttl = compute_ttl_from_headers(response_headers, now)) {
        entry.ttl_seconds = ttl->count();
    }
    return entry;
}

HttpCacheEntry HttpCache::apply_not_modified(
    const HttpCacheEntry& old_entry,
    const std::map<std::string, std::string>& response_headers,
    std::chrono::system_clock::time_point now) {
    HttpCacheEntry updated = old_entry;
    updated.cached_at = now;
    for (const auto& [k, v] : response_headers) {
        std::string lk = to_lower_ascii(k);
        updated.headers[lk] = v;
        if (lk == "content-type") updated.content_type = v;
        else if (lk == "etag") updated.etag = v;
        else if (lk == "last-modified") updated.last_modified = v;
        else if (lk == "cache-control") updated.cache_control = v;
    }
    if (auto ttl = compute_ttl_from_headers(response_headers, now)) {
        updated.ttl_seconds = ttl->count();
    } else {
        updated.ttl_seconds.reset();
    }
    return updated;
}

// ============================================================
// HttpCacheRangeCache
// ============================================================

HttpCacheRangeCache::HttpCacheRangeCache(yv::cache::Cache& cache)
    : root_(cache.bucket(yv::cache::CacheBucket::Wheels) / "http-http-v1" / "ranges") {}

HttpCacheRangeCache::HttpCacheRangeCache(const fs::path& root)
    : root_(root / "http-http-v1" / "ranges") {}

fs::path HttpCacheRangeCache::range_path(std::string_view url,
                                         uint64_t start,
                                         uint64_t end) const {
    yv::cache_key::CacheKeyHasher hasher;
    hasher.write_str(url);
    hasher.write_u64(start);
    hasher.write_u64(end);
    std::string key = yv::cache_key::u64_to_le_hex(hasher.finish());
    std::string_view shard = key.size() >= 2 ? std::string_view(key).substr(0, 2) : std::string_view(key);
    return root_ / fs::path(std::string(shard)) / fs::path(key);
}

bool HttpCacheRangeCache::store(std::string_view url,
                                uint64_t start,
                                uint64_t end,
                                std::string body,
                                std::string_view content_type,
                                std::string_view etag,
                                std::optional<uint64_t> total_size) {
    HttpCacheEntry entry;
    entry.url = std::string(url);
    entry.status_code = 206;
    entry.content_type = std::string(content_type);
    entry.etag = std::string(etag);
    entry.body = std::move(body);
    entry.cached_at = std::chrono::system_clock::now();
    entry.ttl_seconds = 60 * 60 * 24 * 7;  // 7 дней для неизменяемых wheel-диапазонов
    entry.is_partial = true;
    entry.range_start = start;
    entry.range_end = end;
    entry.total_size = total_size;
    if (!etag.empty()) entry.headers["etag"] = std::string(etag);
    if (!content_type.empty()) entry.headers["content-type"] = std::string(content_type);
    atomic_write_text(range_path(url, start, end), entry.serialize());
    return true;
}

std::optional<HttpCacheEntry> HttpCacheRangeCache::load(std::string_view url,
                                                        uint64_t start,
                                                        uint64_t end,
                                                        CachePolicy policy) const {
    if (policy == CachePolicy::NoCache) return std::nullopt;
    fs::path p = range_path(url, start, end);
    std::error_code ec;
    if (!fs::exists(p, ec) || ec) return std::nullopt;
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto entry = HttpCacheEntry::deserialize(content);
    if (!entry) return std::nullopt;
    if (policy == CachePolicy::Offline || policy == CachePolicy::UseCacheAndRefresh) {
        return entry;
    }
    if (!entry->is_fresh()) return std::nullopt;
    return entry;
}

bool HttpCacheRangeCache::contains(std::string_view url, uint64_t start, uint64_t end) const {
    return fs::exists(range_path(url, start, end));
}

void HttpCacheRangeCache::clear() {
    std::error_code ec;
    fs::remove_all(root_, ec);
}

} // namespace yv::client
