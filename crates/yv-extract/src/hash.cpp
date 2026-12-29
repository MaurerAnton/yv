#include "yv/extract.hpp"

#include <array>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <openssl/evp.h>
#include <sstream>

namespace yv::extract {

namespace {

// Реализация BLAKE2b-256 (RFC 7693) с настраиваемой длиной дайджеста 32 байта.
// OpenSSL EVP_blake2b512 не поддерживает 256-битный выход, поэтому реализуем параметризованный BLAKE2b.
class Blake2b256 {
public:
    Blake2b256() {
        h_[0] = 0x6a09e667f3bcc908ULL ^ 0x01010000ULL ^ 32ULL;
        h_[1] = 0xbb67ae8584caa73bULL;
        h_[2] = 0x3c6ef372fe94f82bULL;
        h_[3] = 0xa54ff53a5f1d36f1ULL;
        h_[4] = 0x510e527fade682d1ULL;
        h_[5] = 0x9b05688c2b3e6c1fULL;
        h_[6] = 0x1f83d9abfb41bd6bULL;
        h_[7] = 0x5be0cd19137e2179ULL;
        t_[0] = 0;
        t_[1] = 0;
        buf_len_ = 0;
    }

    void update(const uint8_t* data, std::size_t len) {
        while (len > 0) {
            if (buf_len_ == 128) {
                add_counter(128);
                compress(buf_.data(), false);
                buf_len_ = 0;
            }
            std::size_t take = std::min<std::size_t>(128 - buf_len_, len);
            std::memcpy(buf_.data() + buf_len_, data, take);
            buf_len_ += take;
            data += take;
            len -= take;
        }
    }

    std::array<uint8_t, 32> finalize() {
        add_counter(buf_len_);
        if (buf_len_ < 128) {
            std::memset(buf_.data() + buf_len_, 0, 128 - buf_len_);
        }
        compress(buf_.data(), true);
        std::array<uint8_t, 32> out{};
        for (int i = 0; i < 4; ++i) {
            uint64_t w = h_[i];
            for (int j = 0; j < 8; ++j) {
                out[static_cast<std::size_t>(i * 8 + j)] = static_cast<uint8_t>(w >> (j * 8));
            }
        }
        return out;
    }

private:
    static inline uint64_t rotr64(uint64_t x, unsigned int n) {
        return (x >> n) | (x << (64 - n));
    }

    static inline uint64_t load64_le(const uint8_t* p) {
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) {
            v |= static_cast<uint64_t>(p[i]) << (i * 8);
        }
        return v;
    }

    void add_counter(uint64_t inc) {
        t_[0] += inc;
        if (t_[0] < inc) {
            t_[1]++;
        }
    }

    void compress(const uint8_t* block, bool last) {
        static constexpr uint64_t IV[8] = {
            0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL,
            0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
            0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL,
            0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL
        };
        static constexpr uint8_t SIGMA[12][16] = {
            {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
            {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
            {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
            {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
            {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
            {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
            {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
            {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
            {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
            {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
            {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
            {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3}
        };

        uint64_t m[16];
        for (int i = 0; i < 16; ++i) {
            m[i] = load64_le(block + i * 8);
        }

        uint64_t v[16];
        for (int i = 0; i < 8; ++i) {
            v[i] = h_[i];
            v[i + 8] = IV[i];
        }
        v[12] ^= t_[0];
        v[13] ^= t_[1];
        if (last) {
            v[14] = ~v[14];
        }

        auto G = [&](int a, int b, int c, int d, uint64_t x, uint64_t y) {
            v[a] = v[a] + v[b] + x;
            v[d] = rotr64(v[d] ^ v[a], 32);
            v[c] = v[c] + v[d];
            v[b] = rotr64(v[b] ^ v[c], 24);
            v[a] = v[a] + v[b] + y;
            v[d] = rotr64(v[d] ^ v[a], 16);
            v[c] = v[c] + v[d];
            v[b] = rotr64(v[b] ^ v[c], 63);
        };

        for (int r = 0; r < 12; ++r) {
            const uint8_t* s = SIGMA[r];
            G(0, 4, 8, 12, m[s[0]], m[s[1]]);
            G(1, 5, 9, 13, m[s[2]], m[s[3]]);
            G(2, 6, 10, 14, m[s[4]], m[s[5]]);
            G(3, 7, 11, 15, m[s[6]], m[s[7]]);
            G(0, 5, 10, 15, m[s[8]], m[s[9]]);
            G(1, 6, 11, 12, m[s[10]], m[s[11]]);
            G(2, 7, 8, 13, m[s[12]], m[s[13]]);
            G(3, 4, 9, 14, m[s[14]], m[s[15]]);
        }

        for (int i = 0; i < 8; ++i) {
            h_[i] ^= v[i] ^ v[i + 8];
        }
    }

    uint64_t h_[8]{};
    uint64_t t_[2]{};
    std::array<uint8_t, 128> buf_{};
    std::size_t buf_len_{0};
};

} // namespace

// === Hasher через OpenSSL EVP (непрозрачная структура Impl) ===

struct Hasher::Impl {
    EVP_MD_CTX* ctx{nullptr};
    EVP_MD_CTX* blake2_ctx{nullptr};  // зарезервировано
    Blake2b256 blake2b256;
    bool use_blake2b256{false};

    Impl() = default;
    ~Impl() {
        if (ctx) EVP_MD_CTX_free(ctx);
    }
};

std::string_view hash_algorithm_name(HashAlgorithm algo) {
    switch (algo) {
        case HashAlgorithm::Md5: return "md5";
        case HashAlgorithm::Sha256: return "sha256";
        case HashAlgorithm::Sha384: return "sha384";
        case HashAlgorithm::Sha512: return "sha512";
        case HashAlgorithm::Blake2b256: return "blake2b256";
    }
    return "sha256";
}

Hasher::Hasher(HashAlgorithm algo) : impl_(std::make_unique<Impl>()), algo_(algo) {
    if (algo == HashAlgorithm::Blake2b256) {
        impl_->use_blake2b256 = true;
        return;
    }
    const EVP_MD* md = nullptr;
    switch (algo) {
        case HashAlgorithm::Md5: md = EVP_md5(); break;
        case HashAlgorithm::Sha256: md = EVP_sha256(); break;
        case HashAlgorithm::Sha384: md = EVP_sha384(); break;
        case HashAlgorithm::Sha512: md = EVP_sha512(); break;
        case HashAlgorithm::Blake2b256: break;
    }
    if (!md) {
        throw ExtractError(ExtractError::Kind::Io, "Failed to resolve OpenSSL digest algorithm");
    }
    impl_->ctx = EVP_MD_CTX_new();
    if (!impl_->ctx || EVP_DigestInit_ex(impl_->ctx, md, nullptr) != 1) {
        if (impl_->ctx) {
            EVP_MD_CTX_free(impl_->ctx);
            impl_->ctx = nullptr;
        }
        throw ExtractError(ExtractError::Kind::Io, "Failed to initialize OpenSSL digest context");
    }
}

Hasher::~Hasher() = default;
Hasher::Hasher(Hasher&& other) noexcept = default;
Hasher& Hasher::operator=(Hasher&& other) noexcept = default;

void Hasher::update(const void* data, std::size_t len) {
    if (len == 0) return;
    if (impl_->use_blake2b256) {
        impl_->blake2b256.update(static_cast<const uint8_t*>(data), len);
        return;
    }
    if (EVP_DigestUpdate(impl_->ctx, data, len) != 1) {
        throw ExtractError(ExtractError::Kind::Io, "OpenSSL digest update failed");
    }
}

std::vector<uint8_t> Hasher::finalize() {
    if (impl_->use_blake2b256) {
        auto arr = impl_->blake2b256.finalize();
        return std::vector<uint8_t>(arr.begin(), arr.end());
    }
    unsigned char out[EVP_MAX_MD_SIZE];
    unsigned int out_len = 0;
    if (EVP_DigestFinal_ex(impl_->ctx, out, &out_len) != 1) {
        throw ExtractError(ExtractError::Kind::Io, "OpenSSL digest finalization failed");
    }
    return std::vector<uint8_t>(out, out + out_len);
}

std::string Hasher::finalize_hex() {
    auto bytes = finalize();
    return bytes_to_hex(bytes.data(), bytes.size());
}

std::string bytes_to_hex(const uint8_t* data, std::size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (std::size_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[(data[i] >> 4) & 0x0f];
        out[i * 2 + 1] = kHex[data[i] & 0x0f];
    }
    return out;
}

std::vector<uint8_t> hex_to_bytes(std::string_view hex) {
    auto val = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::vector<uint8_t> out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        int hi = val(hex[i]);
        int lo = val(hex[i + 1]);
        if (hi < 0 || lo < 0) break;
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return out;
}

std::string sha256_hex(std::string_view data) {
    Hasher h(HashAlgorithm::Sha256);
    h.update(data);
    return h.finalize_hex();
}

std::string sha256_file_hex(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw ExtractError(ExtractError::Kind::Io,
                           "Failed to open file for SHA-256 hashing: " + path.string());
    }
    Hasher h(HashAlgorithm::Sha256);
    std::array<char, 65536> buf{};
    while (in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        std::streamsize n = in.gcount();
        if (n > 0) {
            h.update(buf.data(), static_cast<std::size_t>(n));
        }
    }
    return h.finalize_hex();
}

} // namespace yv::extract
