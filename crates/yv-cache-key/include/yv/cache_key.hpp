#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>
#include <set>
#include <map>
#include <optional>
#include <span>
#include <functional>
#include <concepts>
#include <bitset>
#include <array>
#include <algorithm>

namespace yv::cache_key {

// === SeaHash-based CacheKeyHasher ===
// A stable hasher producing u64 output, used for cache key computation.

class CacheKeyHasher {
public:
    CacheKeyHasher() : _a(0x16f11fe89b0d677cULL), _b(0xb480a793d8e6c86cULL),
                       _c(0x6fe2e5aaf078ebc9ULL), _d(0x14f994a4c5259381ULL), _len(0) {}

    void write(const void* data, size_t n) {
        auto bytes = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < n; ++i)
            _buf[_buf_pos++] = bytes[i];
        if (_buf_pos == 8) {
            uint64_t v;
            std::memcpy(&v, _buf, 8);
            push(v);
            _buf_pos = 0;
        }
        _len += n;
    }

    void write_u8(uint8_t v)  { write(&v, 1); }
    void write_u16(uint16_t v) { write_u8(static_cast<uint8_t>(v)); write_u8(static_cast<uint8_t>(v >> 8)); }
    void write_u32(uint32_t v) { write_u16(static_cast<uint16_t>(v)); write_u16(static_cast<uint16_t>(v >> 16)); }
    void write_u64(uint64_t v) { write_u32(static_cast<uint32_t>(v)); write_u32(static_cast<uint32_t>(v >> 32)); }
    void write_u128(__uint128_t v) { write_u64(static_cast<uint64_t>(v)); write_u64(static_cast<uint64_t>(v >> 64)); }
    void write_usize(size_t v) { if constexpr (sizeof(v) == 8) write_u64(v); else write_u32(static_cast<uint32_t>(v)); }
    void write_i8(int8_t v)   { write_u8(static_cast<uint8_t>(v)); }
    void write_i16(int16_t v)  { write_u16(static_cast<uint16_t>(v)); }
    void write_i32(int32_t v)  { write_u32(static_cast<uint32_t>(v)); }
    void write_i64(int64_t v)  { write_u64(static_cast<uint64_t>(v)); }
    void write_i128(__int128_t v) { write_u128(static_cast<__uint128_t>(v)); }
    void write_isize(ptrdiff_t v) { if constexpr (sizeof(v) == 8) write_i64(v); else write_i32(static_cast<int32_t>(v)); }

    uint64_t finish() {
        // Flush remaining bytes
        if (_buf_pos > 0) {
            uint64_t v = 0;
            std::memcpy(&v, _buf, _buf_pos);
            push(v);
        }
        return diffuse(_a ^ _b ^ _c ^ _d ^ _len);
    }

private:
    static inline uint64_t diffuse(uint64_t v) {
        v ^= v >> 32;
        v *= 0xe9846af9b1a615dULL;
        v ^= v >> 32;
        v *= 0xe9846af9b1a615dULL;
        v ^= v >> 28;
        return v;
    }

    void push(uint64_t x) {
        _a ^= x;
        uint64_t y = _d;
        _d = _c;
        _c = _b;
        _b = ((y << 44) | (y >> 20));
        _b ^= _a;
        uint64_t t = _a;
        _a = ((_a << 1) | (_a >> 63));
        _b ^= t;
        _a = (_a << 24) | (_a >> 40);
        _b = (_b << 56) | (_b >> 8);
    }

    uint64_t _a, _b, _c, _d;
    size_t _len = 0;
    uint8_t _buf[8] = {};
    int _buf_pos = 0;
};

// === CacheKey trait ===

/// Concept for types that can produce a stable cache key.
template <typename T>
concept CacheKeyable = requires(const T& v, CacheKeyHasher& h) {
    { v.cache_key(h) } -> std::same_as<void>;
};

// === Built-in implementations ===

inline void cache_key(bool v, CacheKeyHasher& h) { h.write_u8(v ? 1 : 0); }
inline void cache_key(char v, CacheKeyHasher& h) { h.write_u32(static_cast<uint32_t>(v)); }
inline void cache_key(uint8_t v, CacheKeyHasher& h) { h.write_u8(v); }
inline void cache_key(uint16_t v, CacheKeyHasher& h) { h.write_u16(v); }
inline void cache_key(uint32_t v, CacheKeyHasher& h) { h.write_u32(v); }
inline void cache_key(uint64_t v, CacheKeyHasher& h) { h.write_u64(v); }
inline void cache_key(int8_t v, CacheKeyHasher& h) { h.write_i8(v); }
inline void cache_key(int16_t v, CacheKeyHasher& h) { h.write_i16(v); }
inline void cache_key(int32_t v, CacheKeyHasher& h) { h.write_i32(v); }
inline void cache_key(int64_t v, CacheKeyHasher& h) { h.write_i64(v); }
inline void cache_key(size_t v, CacheKeyHasher& h) { h.write_usize(v); }
inline void cache_key(ptrdiff_t v, CacheKeyHasher& h) { h.write_isize(v); }

inline void cache_key(std::string_view v, CacheKeyHasher& h) {
    h.write(v.data(), v.size());
}
inline void cache_key(const std::string& v, CacheKeyHasher& h) {
    h.write(v.data(), v.size());
}

template <CacheKeyable T>
inline void cache_key(const std::optional<T>& v, CacheKeyHasher& h) {
    if (v) {
        cache_key(size_t(1), h);
        v->cache_key(h);
    } else {
        cache_key(size_t(0), h);
    }
}

template <CacheKeyable T>
inline void cache_key(const std::vector<T>& v, CacheKeyHasher& h) {
    cache_key(v.size(), h);
    for (const auto& item : v) item.cache_key(h);
}

template <CacheKeyable T>
inline void cache_key(const std::set<T>& v, CacheKeyHasher& h) {
    cache_key(v.size(), h);
    for (const auto& item : v) item.cache_key(h);
}

template <CacheKeyable K, CacheKeyable V>
inline void cache_key(const std::map<K, V>& v, CacheKeyHasher& h) {
    cache_key(v.size(), h);
    for (const auto& [k, val] : v) { k.cache_key(h); val.cache_key(h); }
}

// === Digest helpers ===

/// Compute a hex string hash from a CacheKeyable object (stable across platforms).
template <CacheKeyable T>
std::string cache_digest(const T& hashable) {
    CacheKeyHasher h;
    hashable.cache_key(h);
    uint64_t val = h.finish();
    // to_le_bytes then hex encode
    char buf[17];
    snprintf(buf, sizeof(buf), "%016llx",
             static_cast<unsigned long long>(val)); // little-endian encoding
    return {buf};
}

/// Compute a hex string hash from a std::hash-compatible object.
inline std::string hash_digest(const auto& hashable) {
    CacheKeyHasher h;
    using std::hash;
    size_t hv = hash<decltype(hashable)>{}(hashable);
    h.write_usize(hv);
    uint64_t val = h.finish();
    char buf[17];
    snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(val));
    return {buf};
}

/// Normalize a name for use in a cache entry (replace non-alphanumeric with dashes).
inline std::optional<std::string> cache_name(std::string_view name, std::optional<size_t> max_len = std::nullopt) {
    size_t limit = max_len.value_or(SIZE_MAX);

    bool all_hex = true;
    for (char c : name) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) { all_hex = false; break; }
    }
    if (all_hex) {
        if (name.empty()) return std::nullopt;
        return std::string(name.substr(0, std::min(limit, name.size())));
    }

    std::string normalized;
    normalized.reserve(std::min(name.size(), limit));
    bool dash = false;
    size_t i = 0;
    for (char c : name) {
        if (i >= limit) break; i++;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
            dash = false;
            normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        } else {
            if (!dash) { normalized.push_back('-'); dash = true; }
        }
    }
    while (!normalized.empty() && normalized.back() == '-') normalized.pop_back();
    if (normalized.empty()) return std::nullopt;
    return normalized;
}

// === CanonicalUrl ===
// Normalizes URLs for stable internal comparison (strips credentials, .git suffixes, etc.)

class CanonicalUrl {
public:
    explicit CanonicalUrl(std::string url);
    explicit CanonicalUrl(std::string_view url);

    const std::string& str() const { return _url; }

    void cache_key(CacheKeyHasher& h) const { yv::cache_key::cache_key(std::string_view(_url), h); }

    bool operator==(const CanonicalUrl& o) const { return _url == o._url; }
    bool operator!=(const CanonicalUrl& o) const { return _url != o._url; }
    bool operator<(const CanonicalUrl& o) const { return _url < o._url; }

private:
    std::string _url;
};

// === RepositoryUrl ===
// Strips commits/tags/fragments to identify the underlying repo.

class RepositoryUrl {
public:
    explicit RepositoryUrl(std::string url, std::optional<bool> lfs = std::nullopt);

    const std::string& str() const { return _url; }
    std::optional<bool> lfs() const { return _lfs; }
    void with_lfs(std::optional<bool> lfs) { _lfs = lfs; }

    void cache_key(CacheKeyHasher& h) const {
        yv::cache_key::cache_key(std::string_view(_url), h);
        if (_lfs == true) cache_key(uint8_t(1), h);
    }

    bool operator==(const RepositoryUrl& o) const { return _url == o._url && _lfs == o._lfs; }
    bool operator<(const RepositoryUrl& o) const { return _url < o._url; }

private:
    std::string _url;
    std::optional<bool> _lfs;
};

} // namespace yv::cache_key
