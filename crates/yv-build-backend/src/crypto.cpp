// yv-build-backend: криптографические хеши (OpenSSL SHA-256) и сжатие (ZLIB CRC32 / DEFLATE / GZIP)

#include "yv/build_backend/archive_writer.hpp"
#include "yv/build_backend/settings.hpp"

#include <zlib.h>
#include <openssl/evp.h>

#include <array>
#include <cstdlib>
#include <stdexcept>

namespace yv::build_backend {

namespace {

constexpr char kBase64Url[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

std::string base64url_nopad(const std::uint8_t* data, std::size_t len) {
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    std::size_t i = 0;
    while (i + 3 <= len) {
        std::uint32_t n = (static_cast<std::uint32_t>(data[i]) << 16) |
                          (static_cast<std::uint32_t>(data[i + 1]) << 8) |
                          static_cast<std::uint32_t>(data[i + 2]);
        out.push_back(kBase64Url[(n >> 18) & 63]);
        out.push_back(kBase64Url[(n >> 12) & 63]);
        out.push_back(kBase64Url[(n >> 6) & 63]);
        out.push_back(kBase64Url[n & 63]);
        i += 3;
    }
    if (i + 1 == len) {
        std::uint32_t n = static_cast<std::uint32_t>(data[i]) << 16;
        out.push_back(kBase64Url[(n >> 18) & 63]);
        out.push_back(kBase64Url[(n >> 12) & 63]);
    } else if (i + 2 == len) {
        std::uint32_t n = (static_cast<std::uint32_t>(data[i]) << 16) |
                          (static_cast<std::uint32_t>(data[i + 1]) << 8);
        out.push_back(kBase64Url[(n >> 18) & 63]);
        out.push_back(kBase64Url[(n >> 12) & 63]);
        out.push_back(kBase64Url[(n >> 6) & 63]);
    }
    return out;
}

} // namespace

std::vector<std::uint8_t> sha256_bytes(const void* data, std::size_t len) {
    std::vector<std::uint8_t> digest(EVP_MAX_MD_SIZE);
    unsigned int out_len = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidWheel,
                                "Failed to allocate OpenSSL EVP_MD_CTX");
    }
    bool ok = EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 &&
              EVP_DigestUpdate(ctx, data, len) == 1 &&
              EVP_DigestFinal_ex(ctx, digest.data(), &out_len) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidWheel,
                                "OpenSSL SHA-256 computation failed");
    }
    digest.resize(out_len);
    return digest;
}

std::string sha256_hex(const void* data, std::size_t len) {
    auto bytes = sha256_bytes(data, len);
    static constexpr char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (auto b : bytes) {
        out.push_back(hex[b >> 4]);
        out.push_back(hex[b & 0x0F]);
    }
    return out;
}

std::string sha256_hex(std::string_view data) {
    return sha256_hex(data.data(), data.size());
}

std::string sha256_base64url_nopad(const void* data, std::size_t len) {
    auto bytes = sha256_bytes(data, len);
    return base64url_nopad(bytes.data(), bytes.size());
}

std::string sha256_base64url_nopad(std::string_view data) {
    return sha256_base64url_nopad(data.data(), data.size());
}

std::uint32_t crc32_bytes(const void* data, std::size_t len) {
    if (len == 0) return 0;
    return static_cast<std::uint32_t>(
        ::crc32(0L, static_cast<const Bytef*>(data), static_cast<uInt>(len)));
}

std::vector<std::uint8_t> deflate_raw(const void* data, std::size_t len, int level) {
    z_stream zs{};
    if (deflateInit2(&zs, level, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw BuildBackendError(BuildBackendError::Kind::ZipError,
                                "Failed to initialize zlib deflate stream");
    }
    zs.next_in = const_cast<Bytef*>(static_cast<const Bytef*>(data));
    zs.avail_in = static_cast<uInt>(len);

    std::vector<std::uint8_t> out;
    std::array<std::uint8_t, 16384> chunk{};
    int ret = Z_OK;
    do {
        zs.next_out = chunk.data();
        zs.avail_out = static_cast<uInt>(chunk.size());
        ret = deflate(&zs, Z_FINISH);
        if (ret == Z_STREAM_ERROR) {
            deflateEnd(&zs);
            throw BuildBackendError(BuildBackendError::Kind::ZipError,
                                    "zlib deflate stream error");
        }
        std::size_t have = chunk.size() - zs.avail_out;
        out.insert(out.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(have));
    } while (zs.avail_out == 0);
    deflateEnd(&zs);
    return out;
}

std::vector<std::uint8_t> gzip_compress(const void* data, std::size_t len, int level) {
    z_stream zs{};
    if (deflateInit2(&zs, level, Z_DEFLATED, MAX_WBITS + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw BuildBackendError(BuildBackendError::Kind::TarError,
                                "Failed to initialize zlib gzip stream");
    }
    zs.next_in = const_cast<Bytef*>(static_cast<const Bytef*>(data));
    zs.avail_in = static_cast<uInt>(len);

    std::vector<std::uint8_t> out;
    std::array<std::uint8_t, 16384> chunk{};
    int ret = Z_OK;
    do {
        zs.next_out = chunk.data();
        zs.avail_out = static_cast<uInt>(chunk.size());
        ret = deflate(&zs, Z_FINISH);
        if (ret == Z_STREAM_ERROR) {
            deflateEnd(&zs);
            throw BuildBackendError(BuildBackendError::Kind::TarError,
                                    "zlib gzip stream error");
        }
        std::size_t have = chunk.size() - zs.avail_out;
        out.insert(out.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(have));
    } while (zs.avail_out == 0);
    deflateEnd(&zs);
    return out;
}

std::int64_t deterministic_build_epoch() {
    if (const char* env = std::getenv("SOURCE_DATE_EPOCH"); env && *env) {
        char* endp = nullptr;
        long long v = std::strtoll(env, &endp, 10);
        if (endp != env && v > 0) {
            return static_cast<std::int64_t>(v);
        }
    }
    // 2020-02-02 00:00:00 UTC (постоянная метка времени для детерминированных сборок)
    return 1580601600LL;
}

} // namespace yv::build_backend
