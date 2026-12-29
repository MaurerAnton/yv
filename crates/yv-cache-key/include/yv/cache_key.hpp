#pragma once

#include "yv/redacted.hpp"
#include "yv/static.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace yv::cache_key {

// ── SeaHash 4.1.0 compatible CacheKeyHasher ───────────────────────────────
//
// Matches `seahash 4.1.0` `SeaHasher` used by upstream `uv-cache-key`.
// Buffers incoming bytes into 32-byte chunks; flushes full 32-byte chunks
// across lanes (a, b, c, d); at finish(), processes the remaining <32 bytes
// cyclically in 8-byte chunks (and final <8 bytes).

class CacheKeyHasher {
public:
    CacheKeyHasher() = default;

    void write(const void* data, std::size_t n) {
        if (n == 0) return;
        const auto* bytes = static_cast<const uint8_t*>(data);
        written_ += n;
        std::size_t offset = 0;
        // If buffer already partially filled, fill to 32 bytes.
        if (buf_len_ > 0) {
            std::size_t take = std::min<std::size_t>(32 - buf_len_, n);
            std::memcpy(buf_.data() + buf_len_, bytes, take);
            buf_len_ += take;
            offset += take;
            if (buf_len_ == 32) {
                flush_block_32(buf_.data());
                buf_len_ = 0;
            }
        }
        // Process full 32-byte blocks directly.
        while (n - offset >= 32) {
            flush_block_32(bytes + offset);
            offset += 32;
        }
        // Buffer remaining bytes (< 32).
        if (offset < n) {
            std::size_t rem = n - offset;
            std::memcpy(buf_.data() + buf_len_, bytes + offset, rem);
            buf_len_ += rem;
        }
    }

    void write_u8(uint8_t v) { write(&v, 1); }
    void write_u16(uint16_t v) {
        uint8_t b[2] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8)};
        write(b, 2);
    }
    void write_u32(uint32_t v) {
        uint8_t b[4] = {
            static_cast<uint8_t>(v),
            static_cast<uint8_t>(v >> 8),
            static_cast<uint8_t>(v >> 16),
            static_cast<uint8_t>(v >> 24)};
        write(b, 4);
    }
    void write_u64(uint64_t v) {
        uint8_t b[8];
        for (int i = 0; i < 8; ++i) b[i] = static_cast<uint8_t>(v >> (i * 8));
        write(b, 8);
    }
    void write_u128(__uint128_t v) {
        write_u64(static_cast<uint64_t>(v));
        write_u64(static_cast<uint64_t>(v >> 64));
    }
    void write_usize(std::size_t v) {
        if constexpr (sizeof(std::size_t) == 8) write_u64(v);
        else write_u32(static_cast<uint32_t>(v));
    }
    void write_i8(int8_t v) { write_u8(static_cast<uint8_t>(v)); }
    void write_i16(int16_t v) { write_u16(static_cast<uint16_t>(v)); }
    void write_i32(int32_t v) { write_u32(static_cast<uint32_t>(v)); }
    void write_i64(int64_t v) { write_u64(static_cast<uint64_t>(v)); }
    void write_i128(__int128_t v) { write_u128(static_cast<__uint128_t>(v)); }
    void write_isize(std::ptrdiff_t v) {
        if constexpr (sizeof(std::ptrdiff_t) == 8) write_i64(v);
        else write_i32(static_cast<int32_t>(v));
    }

    /// Write a Rust-Hash-compatible string (bytes + 0xff terminator).
    void write_str(std::string_view s) {
        write(s.data(), s.size());
        write_u8(0xff);
    }

    uint64_t finish() const {
        uint64_t a = a_, b = b_, c = c_, d = d_;
        std::size_t pos = 0;
        std::size_t lane = 0;
        while (buf_len_ - pos >= 8) {
            uint64_t v = 0;
            std::memcpy(&v, buf_.data() + pos, 8);
            switch (lane % 4) {
                case 0: a = diffuse(a ^ v); break;
                case 1: b = diffuse(b ^ v); break;
                case 2: c = diffuse(c ^ v); break;
                case 3: d = diffuse(d ^ v); break;
            }
            pos += 8;
            ++lane;
        }
        if (pos < buf_len_) {
            uint64_t v = 0;
            std::memcpy(&v, buf_.data() + pos, buf_len_ - pos);
            switch (lane % 4) {
                case 0: a = diffuse(a ^ v); break;
                case 1: b = diffuse(b ^ v); break;
                case 2: c = diffuse(c ^ v); break;
                case 3: d = diffuse(d ^ v); break;
            }
        }
        return diffuse(a ^ b ^ c ^ d ^ static_cast<uint64_t>(written_));
    }

private:
    static inline uint64_t diffuse(uint64_t x) {
        constexpr uint64_t kMul = 0x6eed0e9da4d94a4fULL;
        x *= kMul;
        uint64_t s1 = x >> 32;
        uint64_t s2 = x >> 60;
        x ^= s1 >> s2;
        x *= kMul;
        return x;
    }

    void flush_block_32(const uint8_t* block) {
        uint64_t x0 = 0, x1 = 0, x2 = 0, x3 = 0;
        std::memcpy(&x0, block, 8);
        std::memcpy(&x1, block + 8, 8);
        std::memcpy(&x2, block + 16, 8);
        std::memcpy(&x3, block + 24, 8);
        a_ = diffuse(a_ ^ x0);
        b_ = diffuse(b_ ^ x1);
        c_ = diffuse(c_ ^ x2);
        d_ = diffuse(d_ ^ x3);
    }

    uint64_t a_ = 0x16f11fe89b0d677cULL;
    uint64_t b_ = 0xb480a793d8e6c86cULL;
    uint64_t c_ = 0x6fe2e5aaf078ebc9ULL;
    uint64_t d_ = 0x14f994a4c5259381ULL;
    std::array<uint8_t, 32> buf_{};
    std::size_t buf_len_ = 0;
    std::size_t written_ = 0;
};

// ── CacheKey concept & helpers ────────────────────────────────────────────

/// Concept for types that can produce a stable cache key.
template <typename T>
concept CacheKeyable = requires(const T& v, CacheKeyHasher& h) {
    { v.cache_key(h) } -> std::same_as<void>;
};

inline void cache_key(bool v, CacheKeyHasher& h) { h.write_u8(v ? 1 : 0); }
inline void cache_key(char v, CacheKeyHasher& h) { h.write_u32(static_cast<uint32_t>(static_cast<unsigned char>(v))); }
inline void cache_key(uint8_t v, CacheKeyHasher& h) { h.write_u8(v); }
inline void cache_key(uint16_t v, CacheKeyHasher& h) { h.write_u16(v); }
inline void cache_key(uint32_t v, CacheKeyHasher& h) { h.write_u32(v); }
inline void cache_key(uint64_t v, CacheKeyHasher& h) { h.write_u64(v); }
inline void cache_key(int8_t v, CacheKeyHasher& h) { h.write_i8(v); }
inline void cache_key(int16_t v, CacheKeyHasher& h) { h.write_i16(v); }
inline void cache_key(int32_t v, CacheKeyHasher& h) { h.write_i32(v); }
inline void cache_key(int64_t v, CacheKeyHasher& h) { h.write_i64(v); }
template <typename T>
    requires (std::same_as<T, std::size_t> && !std::same_as<std::size_t, uint64_t> && !std::same_as<std::size_t, uint32_t>)
inline void cache_key(T v, CacheKeyHasher& h) { h.write_usize(v); }
template <typename T>
    requires (std::same_as<T, std::ptrdiff_t> && !std::same_as<std::ptrdiff_t, int64_t> && !std::same_as<std::ptrdiff_t, int32_t>)
inline void cache_key(T v, CacheKeyHasher& h) { h.write_isize(v); }

/// Rust-Hash-compatible string encoding (appends 0xff terminator).
inline void cache_key_str(std::string_view v, CacheKeyHasher& h) {
    h.write_str(v);
}

inline void cache_key(const std::string& v, CacheKeyHasher& h) {
    h.write_str(v);
}

inline void cache_key(const std::filesystem::path& v, CacheKeyHasher& h) {
    h.write_str(v.generic_string());
}

inline void cache_key(const DisplaySafeUrl& v, CacheKeyHasher& h) {
    h.write_str(v.as_str());
}

template <CacheKeyable T>
inline void cache_key(const std::optional<T>& v, CacheKeyHasher& h) {
    if (v) {
        h.write_usize(1);
        v->cache_key(h);
    } else {
        h.write_usize(0);
    }
}

template <CacheKeyable T>
inline void cache_key(const std::vector<T>& v, CacheKeyHasher& h) {
    h.write_usize(v.size());
    for (const auto& item : v) item.cache_key(h);
}

template <CacheKeyable T>
inline void cache_key(const std::set<T>& v, CacheKeyHasher& h) {
    h.write_usize(v.size());
    for (const auto& item : v) item.cache_key(h);
}

template <CacheKeyable K, CacheKeyable V>
inline void cache_key(const std::map<K, V>& v, CacheKeyHasher& h) {
    h.write_usize(v.size());
    for (const auto& [k, val] : v) {
        k.cache_key(h);
        val.cache_key(h);
    }
}

/// Helper wrapper for cache_key-able primitives.
template <typename T>
struct CacheKeyValue {
    T value;
    void cache_key(CacheKeyHasher& h) const {
        yv::cache_key::cache_key(value, h);
    }
};

// ── Digest helpers ────────────────────────────────────────────────────────

/// Convert u64 to 16-char lowercase hex using little-endian byte order (matches uv-cache-key::to_hex).
std::string u64_to_le_hex(uint64_t num);

/// Compute 16-char lowercase hex digest using CacheKeyHasher (matches uv cache_digest).
template <CacheKeyable T>
std::string cache_digest(const T& hashable) {
    CacheKeyHasher h;
    hashable.cache_key(h);
    return u64_to_le_hex(h.finish());
}

/// Overload for strings (Rust-Hash-compatible str encoding).
inline std::string cache_digest(std::string_view sv) {
    CacheKeyHasher h;
    h.write_str(sv);
    return u64_to_le_hex(h.finish());
}

inline std::string cache_digest(const DisplaySafeUrl& url) {
    return cache_digest(url.as_str());
}

/// Compute 16-char lowercase hex digest from std::hash-compatible object.
template <typename T>
std::string hash_digest(const T& hashable) {
    CacheKeyHasher h;
    std::size_t hv = std::hash<T>{}(hashable);
    h.write_usize(hv);
    return u64_to_le_hex(h.finish());
}

/// Normalize a name for use in a cache entry (replace non-alphanumeric with dashes, lowercase).
std::optional<std::string> cache_name(std::string_view name, std::optional<std::size_t> max_len = std::nullopt);

// ── CanonicalUrl ──────────────────────────────────────────────────────────

/// Wrapper around DisplaySafeUrl representing the canonical version of a URL.
class CanonicalUrl {
public:
    explicit CanonicalUrl(std::string url);
    explicit CanonicalUrl(std::string_view url);
    explicit CanonicalUrl(DisplaySafeUrl url);

    /// Canonicalize URL, applying Git source rules when scheme starts with `git+`.
    static CanonicalUrl from_url(DisplaySafeUrl url);

    /// Apply Git source normalization even without `git+` prefix.
    static CanonicalUrl for_git_source(DisplaySafeUrl url);

    const std::string& str() const noexcept { return _url; }
    const DisplaySafeUrl& url() const noexcept { return _safe_url_; }

    void cache_key(CacheKeyHasher& h) const { yv::cache_key::cache_key(_url, h); }

    bool operator==(const CanonicalUrl& o) const { return _url == o._url; }
    bool operator!=(const CanonicalUrl& o) const { return _url != o._url; }
    bool operator<(const CanonicalUrl& o) const { return _url < o._url; }

private:
    static CanonicalUrl canonicalize(DisplaySafeUrl url, bool is_git);

    DisplaySafeUrl _safe_url_;
    std::string _url;
};

// ── GitUpstreamUrl (parity with uv-cache-key) ─────────────────────────────

/// Canonical repository identity for a Git upstream URL independent of revision / query / fragment.
class GitUpstreamUrl {
public:
    explicit GitUpstreamUrl(const DisplaySafeUrl& url);
    static GitUpstreamUrl parse(std::string_view url);

    const DisplaySafeUrl& as_url() const noexcept { return _url; }
    const std::string& str() const noexcept { return _raw; }

    /// Hash this upstream and the LFS setting for checkout cache separation.
    std::string checkout_digest(bool lfs_enabled) const;

    void cache_key(CacheKeyHasher& h) const { yv::cache_key::cache_key(_raw, h); }

    bool operator==(const GitUpstreamUrl& o) const { return _raw == o._raw; }
    bool operator!=(const GitUpstreamUrl& o) const { return _raw != o._raw; }
    bool operator<(const GitUpstreamUrl& o) const { return _raw < o._raw; }

private:
    DisplaySafeUrl _url;
    std::string _raw;
};

// ── RepositoryUrl (legacy compatibility) ──────────────────────────────────

class RepositoryUrl {
public:
    explicit RepositoryUrl(std::string url, std::optional<bool> lfs = std::nullopt);

    const std::string& str() const noexcept { return _url; }
    std::optional<bool> lfs() const noexcept { return _lfs; }
    void with_lfs(std::optional<bool> lfs) { _lfs = lfs; }

    void cache_key(CacheKeyHasher& h) const {
        yv::cache_key::cache_key(_url, h);
        if (_lfs == true) yv::cache_key::cache_key(uint8_t(1), h);
    }

    bool operator==(const RepositoryUrl& o) const { return _url == o._url && _lfs == o._lfs; }
    bool operator<(const RepositoryUrl& o) const { return _url < o._url; }

private:
    std::string _url;
    std::optional<bool> _lfs;
};

} // namespace yv::cache_key

template <>
struct std::hash<yv::cache_key::CanonicalUrl> {
    std::size_t operator()(const yv::cache_key::CanonicalUrl& u) const noexcept {
        return std::hash<std::string_view>{}(u.str());
    }
};

template <>
struct std::hash<yv::cache_key::GitUpstreamUrl> {
    std::size_t operator()(const yv::cache_key::GitUpstreamUrl& u) const noexcept {
        return std::hash<std::string_view>{}(u.str());
    }
};
