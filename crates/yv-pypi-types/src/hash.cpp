// Реализация хеширования дистрибутивов: OpenSSL EVP (MD5/SHA256/SHA384/SHA512/BLAKE2B-256)

#include "yv/pypi_types/hash.hpp"

#include <openssl/evp.h>
#include <openssl/provider.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <memory>

namespace yv::pypi {

namespace {

constexpr char kHexDigits[] = "0123456789abcdef";

std::string bytes_to_hex(std::span<const uint8_t> bytes) {
    std::string out;
    out.resize(bytes.size() * 2);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        out[i * 2] = kHexDigits[bytes[i] >> 4];
        out[i * 2 + 1] = kHexDigits[bytes[i] & 0x0f];
    }
    return out;
}

int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

std::string normalize_lower_hex(std::string_view hex) {
    std::string out(hex.size(), '\0');
    for (std::size_t i = 0; i < hex.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(hex[i]);
        out[i] = static_cast<char>(std::tolower(c));
    }
    return out;
}

// Чистая реализация BLAKE2b с длиной выхода 32 байта (RFC 7693) как надёжный фолбэк.
struct Blake2bState {
    uint64_t h[8];
    uint64_t t[2];
    uint8_t buf[128];
    std::size_t buflen{0};

    void init(std::size_t outlen) {
        static constexpr uint64_t iv[8] = {
            0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL,
            0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
            0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL,
            0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL
        };
        for (int i = 0; i < 8; ++i) h[i] = iv[i];
        h[0] ^= 0x01010000ULL ^ static_cast<uint64_t>(outlen);
        t[0] = 0;
        t[1] = 0;
        buflen = 0;
    }

    static uint64_t rotr64(uint64_t x, int n) {
        return (x >> n) | (x << (64 - n));
    }

    static uint64_t load_le64(const uint8_t* p) {
        uint64_t v = 0;
        for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
        return v;
    }

    static void store_le64(uint8_t* p, uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            p[i] = static_cast<uint8_t>(v & 0xff);
            v >>= 8;
        }
    }

    void compress(const uint8_t block[128], bool last) {
        static constexpr uint64_t sigma[12][16] = {
            {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15},
            {14,10,4,8,9,15,13,6,1,12,0,2,11,7,5,3},
            {11,8,12,0,5,2,15,13,10,14,3,6,7,1,9,4},
            {7,9,3,1,13,12,11,14,2,6,5,10,4,0,15,8},
            {9,0,5,7,2,4,10,15,14,1,11,12,6,8,3,13},
            {2,12,6,10,0,11,8,3,4,13,7,5,15,14,1,9},
            {12,5,1,15,14,13,4,10,0,7,6,3,9,2,8,11},
            {13,11,7,14,12,1,3,9,5,0,15,4,8,6,2,10},
            {6,15,14,9,11,3,0,8,12,2,13,7,1,4,10,5},
            {10,2,8,4,7,6,1,5,15,11,9,14,3,12,13,0},
            {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15},
            {14,10,4,8,9,15,13,6,1,12,0,2,11,7,5,3}
        };
        uint64_t m[16];
        for (int i = 0; i < 16; ++i) m[i] = load_le64(block + i * 8);
        uint64_t v[16];
        for (int i = 0; i < 8; ++i) {
            v[i] = h[i];
            v[i + 8] = 0x6a09e667f3bcc908ULL + (i == 0 ? 1 : 0) * 0ULL;
        }
        static constexpr uint64_t iv[8] = {
            0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL,
            0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
            0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL,
            0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL
        };
        for (int i = 0; i < 8; ++i) v[i + 8] = iv[i];
        v[12] ^= t[0];
        v[13] ^= t[1];
        if (last) v[14] = ~v[14];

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
            const uint64_t* s = sigma[r];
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
            h[i] ^= v[i] ^ v[i + 8];
        }
    }

    void update(const uint8_t* data, std::size_t len) {
        while (len > 0) {
            if (buflen == 128) {
                t[0] += 128;
                if (t[0] < 128) ++t[1];
                compress(buf, false);
                buflen = 0;
            }
            std::size_t take = std::min<std::size_t>(128 - buflen, len);
            std::memcpy(buf + buflen, data, take);
            buflen += take;
            data += take;
            len -= take;
        }
    }

    std::vector<uint8_t> finalize(std::size_t outlen) {
        t[0] += buflen;
        if (t[0] < buflen) ++t[1];
        std::memset(buf + buflen, 0, 128 - buflen);
        compress(buf, true);
        std::vector<uint8_t> out(outlen);
        uint8_t full[64];
        for (int i = 0; i < 8; ++i) store_le64(full + i * 8, h[i]);
        std::memcpy(out.data(), full, outlen);
        return out;
    }
};

const EVP_MD* lookup_evp_md(HashAlgorithm algo) {
    switch (algo) {
    case HashAlgorithm::Md5:    return EVP_md5();
    case HashAlgorithm::Sha256: return EVP_sha256();
    case HashAlgorithm::Sha384: return EVP_sha384();
    case HashAlgorithm::Sha512: return EVP_sha512();
    case HashAlgorithm::Blake2b: {
        const EVP_MD* md = EVP_get_digestbyname("blake2b256");
        if (md) return md;
        md = EVP_get_digestbyname("BLAKE2B-256");
        if (md) return md;
        return EVP_get_digestbyname("blake2b512");
    }
    }
    return nullptr;
}

struct EvpCtxDeleter {
    void operator()(EVP_MD_CTX* ctx) const noexcept {
        if (ctx) EVP_MD_CTX_free(ctx);
    }
};

struct EvpMdDeleter {
    void operator()(const EVP_MD* md) const noexcept {
        if (md) EVP_MD_free(const_cast<EVP_MD*>(md));
    }
};

} // namespace

// ============================================================================
// HashAlgorithm
// ============================================================================

std::string_view to_string(HashAlgorithm algo) {
    switch (algo) {
    case HashAlgorithm::Md5:     return "md5";
    case HashAlgorithm::Sha256:  return "sha256";
    case HashAlgorithm::Sha384:  return "sha384";
    case HashAlgorithm::Sha512:  return "sha512";
    case HashAlgorithm::Blake2b: return "blake2b";
    }
    return "unknown";
}

std::size_t digest_size_bytes(HashAlgorithm algo) {
    switch (algo) {
    case HashAlgorithm::Md5:     return 16;
    case HashAlgorithm::Sha256:  return 32;
    case HashAlgorithm::Sha384:  return 48;
    case HashAlgorithm::Sha512:  return 64;
    case HashAlgorithm::Blake2b: return 32;
    }
    return 0;
}

std::variant<HashAlgorithm, HashError> parse_hash_algorithm(std::string_view s) {
    if (s == "md5")     return HashAlgorithm::Md5;
    if (s == "sha256")  return HashAlgorithm::Sha256;
    if (s == "sha384")  return HashAlgorithm::Sha384;
    if (s == "sha512")  return HashAlgorithm::Sha512;
    if (s == "blake2b") return HashAlgorithm::Blake2b;
    return HashError{
        HashError::Kind::UnsupportedHashAlgorithm,
        "Unsupported hash algorithm: " + std::string(s),
        std::string(s)
    };
}

const std::vector<HashAlgorithm>& preferred_hash_algorithms() {
    static const std::vector<HashAlgorithm> kPreferred = {
        HashAlgorithm::Sha512,
        HashAlgorithm::Sha384,
        HashAlgorithm::Sha256,
        HashAlgorithm::Blake2b,
        HashAlgorithm::Md5,
    };
    return kPreferred;
}

std::ostream& operator<<(std::ostream& os, HashAlgorithm algo) {
    return os << to_string(algo);
}

// ============================================================================
// HashDigest
// ============================================================================

HashDigest::HashDigest(HashAlgorithm algorithm, std::string hex_lower)
    : algorithm_(algorithm), digest_(std::move(hex_lower)) {}

HashDigest HashDigest::parse(std::string_view input) {
    auto res = try_parse(input);
    if (std::holds_alternative<HashError>(res)) {
        throw std::get<HashError>(std::move(res));
    }
    return std::get<HashDigest>(std::move(res));
}

std::variant<HashDigest, HashError> HashDigest::try_parse(std::string_view input) {
    if (!input.empty() && input.front() == '#') {
        input.remove_prefix(1);
    }
    auto eq = input.find('=');
    if (eq == std::string_view::npos) {
        return HashError{
            HashError::Kind::InvalidFormat,
            "Invalid hash format (expected `<algorithm>=<digest>`): " + std::string(input),
            std::string(input)
        };
    }
    std::string_view algo_str = input.substr(0, eq);
    std::string_view hex_str = input.substr(eq + 1);
    auto algo_res = parse_hash_algorithm(algo_str);
    if (std::holds_alternative<HashError>(algo_res)) {
        return std::get<HashError>(std::move(algo_res));
    }
    HashAlgorithm algo = std::get<HashAlgorithm>(algo_res);
    auto hex_res = [&]() -> std::variant<HashDigest, HashError> {
        try {
            return HashDigest::from_hex(algo, hex_str);
        } catch (const HashError& e) {
            return e;
        }
    }();
    return hex_res;
}

HashDigest HashDigest::parse_fragment(std::string_view fragment) {
    if (!fragment.empty() && fragment.front() == '#') {
        fragment.remove_prefix(1);
    }
    auto eq = fragment.find('=');
    if (eq == std::string_view::npos) {
        throw HashError{
            HashError::Kind::InvalidFragment,
            "Invalid hash fragment: " + std::string(fragment),
            std::string(fragment)
        };
    }
    std::string_view algo_str = fragment.substr(0, eq);
    std::string_view hex_str = fragment.substr(eq + 1);
    auto algo_res = parse_hash_algorithm(algo_str);
    if (std::holds_alternative<HashError>(algo_res)) {
        throw std::get<HashError>(std::move(algo_res));
    }
    return HashDigest::from_hex(std::get<HashAlgorithm>(algo_res), hex_str);
}

std::optional<HashDigest> HashDigest::parse_url_fragment(std::string_view fragment) {
    if (!fragment.empty() && fragment.front() == '#') {
        fragment.remove_prefix(1);
    }
    std::size_t pos = 0;
    while (pos <= fragment.size()) {
        std::size_t amp = fragment.find('&', pos);
        std::string_view part = (amp == std::string_view::npos)
            ? fragment.substr(pos)
            : fragment.substr(pos, amp - pos);
        if (!part.empty()) {
            auto eq = part.find('=');
            if (eq != std::string_view::npos) {
                std::string_view algo_str = part.substr(0, eq);
                if (std::holds_alternative<HashAlgorithm>(parse_hash_algorithm(algo_str))) {
                    return parse_fragment(part);
                }
            }
        }
        if (amp == std::string_view::npos) break;
        pos = amp + 1;
    }
    return std::nullopt;
}

HashDigest HashDigest::from_bytes(HashAlgorithm algorithm,
                                  std::span<const uint8_t> bytes) {
    return HashDigest(algorithm, bytes_to_hex(bytes));
}

HashDigest HashDigest::from_hex(HashAlgorithm algorithm, std::string_view hex) {
    std::size_t expected_len = digest_size_bytes(algorithm) * 2;
    if (hex.size() != expected_len) {
        throw HashError{
            HashError::Kind::InvalidLength,
            "Invalid digest length for " + std::string(yv::pypi::to_string(algorithm)) +
                ": expected " + std::to_string(expected_len) + " hex characters, got " +
                std::to_string(hex.size()),
            std::string(hex)
        };
    }
    for (char c : hex) {
        if (hex_nibble(c) < 0) {
            throw HashError{
                HashError::Kind::InvalidHex,
                "Invalid hexadecimal digit in digest: " + std::string(hex),
                std::string(hex)
            };
        }
    }
    return HashDigest(algorithm, normalize_lower_hex(hex));
}

std::vector<uint8_t> HashDigest::decode() const {
    std::vector<uint8_t> out;
    out.reserve(digest_.size() / 2);
    for (std::size_t i = 0; i + 1 < digest_.size(); i += 2) {
        int hi = hex_nibble(digest_[i]);
        int lo = hex_nibble(digest_[i + 1]);
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return out;
}

std::string HashDigest::to_string() const {
    return std::string(yv::pypi::to_string(algorithm_)) + "=" + digest_;
}

std::vector<uint8_t> HashDigest::compute_bytes(HashAlgorithm algorithm,
                                               std::span<const uint8_t> data) {
    if (algorithm == HashAlgorithm::Blake2b) {
        // Пробуем OpenSSL BLAKE2B-256 через EVP_MD_fetch.
        if (EVP_MD* fetched = EVP_MD_fetch(nullptr, "BLAKE2B-256", nullptr)) {
            std::unique_ptr<EVP_MD, EvpMdDeleter> md_guard(fetched);
            if (EVP_MD_size(fetched) == 32) {
                std::unique_ptr<EVP_MD_CTX, EvpCtxDeleter> ctx(EVP_MD_CTX_new());
                if (ctx) {
                    if (EVP_DigestInit_ex(ctx.get(), fetched, nullptr) == 1 &&
                        (data.empty() || EVP_DigestUpdate(ctx.get(), data.data(), data.size()) == 1)) {
                        std::vector<uint8_t> out(32);
                        unsigned int out_len = 0;
                        if (EVP_DigestFinal_ex(ctx.get(), out.data(), &out_len) == 1 &&
                            out_len == 32) {
                            return out;
                        }
                    }
                }
            }
        }
        Blake2bState st;
        st.init(32);
        if (!data.empty()) st.update(data.data(), data.size());
        return st.finalize(32);
    }

    const EVP_MD* md = lookup_evp_md(algorithm);
    if (!md) {
        throw HashError{
            HashError::Kind::OpenSslError,
            "OpenSSL digest unavailable for algorithm: " + std::string(yv::pypi::to_string(algorithm))
        };
    }
    std::unique_ptr<EVP_MD_CTX, EvpCtxDeleter> ctx(EVP_MD_CTX_new());
    if (!ctx) {
        throw HashError{
            HashError::Kind::OpenSslError,
            "Failed to allocate OpenSSL EVP_MD_CTX"
        };
    }
    if (EVP_DigestInit_ex(ctx.get(), md, nullptr) != 1) {
        throw HashError{
            HashError::Kind::OpenSslError,
            "EVP_DigestInit_ex failed"
        };
    }
    if (!data.empty() && EVP_DigestUpdate(ctx.get(), data.data(), data.size()) != 1) {
        throw HashError{
            HashError::Kind::OpenSslError,
            "EVP_DigestUpdate failed"
        };
    }
    std::vector<uint8_t> out(digest_size_bytes(algorithm));
    unsigned int out_len = 0;
    if (EVP_DigestFinal_ex(ctx.get(), out.data(), &out_len) != 1) {
        throw HashError{
            HashError::Kind::OpenSslError,
            "EVP_DigestFinal_ex failed"
        };
    }
    out.resize(out_len);
    return out;
}

std::vector<uint8_t> HashDigest::compute_file(HashAlgorithm algorithm,
                                              const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw HashError{
            HashError::Kind::IoError,
            "Failed to open file for hashing: " + path.string()
        };
    }

    if (algorithm == HashAlgorithm::Blake2b) {
        bool used_evp = false;
        std::unique_ptr<EVP_MD_CTX, EvpCtxDeleter> ctx;
        std::unique_ptr<EVP_MD, EvpMdDeleter> md_guard;
        if (EVP_MD* fetched = EVP_MD_fetch(nullptr, "BLAKE2B-256", nullptr)) {
            md_guard.reset(fetched);
            if (EVP_MD_size(fetched) == 32) {
                ctx.reset(EVP_MD_CTX_new());
                if (ctx && EVP_DigestInit_ex(ctx.get(), fetched, nullptr) == 1) {
                    used_evp = true;
                }
            }
        }
        std::array<uint8_t, 65536> buf{};
        if (used_evp) {
            while (file) {
                file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
                std::streamsize n = file.gcount();
                if (n > 0 && EVP_DigestUpdate(ctx.get(), buf.data(), static_cast<std::size_t>(n)) != 1) {
                    throw HashError{HashError::Kind::OpenSslError, "EVP_DigestUpdate failed"};
                }
            }
            std::vector<uint8_t> out(32);
            unsigned int out_len = 0;
            if (EVP_DigestFinal_ex(ctx.get(), out.data(), &out_len) == 1 && out_len == 32) {
                return out;
            }
        }
        Blake2bState st;
        st.init(32);
        file.clear();
        file.seekg(0, std::ios::beg);
        while (file) {
            file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
            std::streamsize n = file.gcount();
            if (n > 0) st.update(buf.data(), static_cast<std::size_t>(n));
        }
        return st.finalize(32);
    }

    const EVP_MD* md = lookup_evp_md(algorithm);
    if (!md) {
        throw HashError{
            HashError::Kind::OpenSslError,
            "OpenSSL digest unavailable for algorithm: " + std::string(yv::pypi::to_string(algorithm))
        };
    }
    std::unique_ptr<EVP_MD_CTX, EvpCtxDeleter> ctx(EVP_MD_CTX_new());
    if (!ctx || EVP_DigestInit_ex(ctx.get(), md, nullptr) != 1) {
        throw HashError{HashError::Kind::OpenSslError, "EVP_DigestInit_ex failed"};
    }
    std::array<uint8_t, 65536> buf{};
    while (file) {
        file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        std::streamsize n = file.gcount();
        if (n > 0 && EVP_DigestUpdate(ctx.get(), buf.data(), static_cast<std::size_t>(n)) != 1) {
            throw HashError{HashError::Kind::OpenSslError, "EVP_DigestUpdate failed"};
        }
    }
    std::vector<uint8_t> out(digest_size_bytes(algorithm));
    unsigned int out_len = 0;
    if (EVP_DigestFinal_ex(ctx.get(), out.data(), &out_len) != 1) {
        throw HashError{HashError::Kind::OpenSslError, "EVP_DigestFinal_ex failed"};
    }
    out.resize(out_len);
    return out;
}

bool HashDigest::verify_bytes(std::span<const uint8_t> data) const {
    auto actual = HashDigest::from_bytes(algorithm_, compute_bytes(algorithm_, data));
    return actual.digest_ == digest_;
}

bool HashDigest::verify_bytes(std::string_view data) const {
    return verify_bytes(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(data.data()), data.size()));
}

bool HashDigest::verify_file(const std::filesystem::path& path) const {
    auto actual = HashDigest::from_bytes(algorithm_, compute_file(algorithm_, path));
    return actual.digest_ == digest_;
}

std::ostream& operator<<(std::ostream& os, const HashDigest& digest) {
    return os << digest.to_string();
}

// ============================================================================
// HashDigests
// ============================================================================

bool HashDigests::has_algorithm(HashAlgorithm algo) const {
    return std::any_of(digests_.begin(), digests_.end(),
                       [algo](const HashDigest& d) { return d.algorithm() == algo; });
}

bool HashDigests::contains(const HashDigest& digest) const {
    return std::find(digests_.begin(), digests_.end(), digest) != digests_.end();
}

bool HashDigests::matches(const HashDigests& expected,
                          const std::vector<HashDigest>& actual) {
    if (expected.is_empty()) return true;
    return std::any_of(expected.digests_.begin(), expected.digests_.end(),
                       [&actual](const HashDigest& e) {
                           return std::find(actual.begin(), actual.end(), e) != actual.end();
                       });
}

HashDigests HashDigests::from_simple_hashes(const std::map<std::string, std::string>& hashes) {
    std::vector<HashDigest> out;
    out.reserve(hashes.size());
    for (const auto& [algo_name, hex] : hashes) {
        auto algo_res = parse_hash_algorithm(algo_name);
        if (std::holds_alternative<HashAlgorithm>(algo_res)) {
            try {
                out.push_back(HashDigest::from_hex(std::get<HashAlgorithm>(algo_res), hex));
            } catch (const HashError&) {
                // Неподходящие по длине/символам хеши из чужого индекса пропускаем.
            }
        }
    }
    return HashDigests(std::move(out));
}

std::map<std::string, std::string> HashDigests::to_map() const {
    std::map<std::string, std::string> out;
    for (const auto& d : digests_) {
        out[std::string(to_string(d.algorithm()))] = d.digest();
    }
    return out;
}

// ============================================================================
// Hashes
// ============================================================================

std::optional<std::string_view> Hashes::get(std::string_view algorithm) const {
    if (algorithm == "md5" && md5) return md5->as_str();
    if (algorithm == "sha256" && sha256) return sha256->as_str();
    if (algorithm == "sha384" && sha384) return sha384->as_str();
    if (algorithm == "sha512" && sha512) return sha512->as_str();
    if (algorithm == "blake2b" && blake2b) return blake2b->as_str();
    return std::nullopt;
}

void Hashes::insert(HashDigest digest) {
    SmallString val(digest.digest());
    switch (digest.algorithm()) {
    case HashAlgorithm::Md5:     md5 = std::move(val); break;
    case HashAlgorithm::Sha256:  sha256 = std::move(val); break;
    case HashAlgorithm::Sha384:  sha384 = std::move(val); break;
    case HashAlgorithm::Sha512:  sha512 = std::move(val); break;
    case HashAlgorithm::Blake2b: blake2b = std::move(val); break;
    }
}

std::vector<std::pair<std::string_view, std::string_view>> Hashes::items() const {
    std::vector<std::pair<std::string_view, std::string_view>> out;
    if (md5)     out.emplace_back("md5", md5->as_str());
    if (sha256)  out.emplace_back("sha256", sha256->as_str());
    if (sha384)  out.emplace_back("sha384", sha384->as_str());
    if (sha512)  out.emplace_back("sha512", sha512->as_str());
    if (blake2b) out.emplace_back("blake2b", blake2b->as_str());
    return out;
}

Hashes Hashes::parse_fragment(std::string_view fragment) {
    auto digest = HashDigest::parse_fragment(fragment);
    Hashes h;
    h.insert(std::move(digest));
    return h;
}

std::optional<Hashes> Hashes::parse_url_fragment(std::string_view fragment) {
    auto digest = HashDigest::parse_url_fragment(fragment);
    if (!digest) return std::nullopt;
    Hashes h;
    h.insert(std::move(*digest));
    return h;
}

Hashes Hashes::parse(std::string_view s) {
    return parse_fragment(s);
}

HashDigests Hashes::to_hash_digests() const {
    HashDigests out;
    if (md5) {
        try { out.push(HashDigest::from_hex(HashAlgorithm::Md5, md5->as_str())); } catch (...) {}
    }
    if (sha256) {
        try { out.push(HashDigest::from_hex(HashAlgorithm::Sha256, sha256->as_str())); } catch (...) {}
    }
    if (sha384) {
        try { out.push(HashDigest::from_hex(HashAlgorithm::Sha384, sha384->as_str())); } catch (...) {}
    }
    if (sha512) {
        try { out.push(HashDigest::from_hex(HashAlgorithm::Sha512, sha512->as_str())); } catch (...) {}
    }
    if (blake2b) {
        try { out.push(HashDigest::from_hex(HashAlgorithm::Blake2b, blake2b->as_str())); } catch (...) {}
    }
    return out;
}

nlohmann::json Hashes::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    if (md5)     j["md5"] = md5->str();
    if (sha256)  j["sha256"] = sha256->str();
    if (sha384)  j["sha384"] = sha384->str();
    if (sha512)  j["sha512"] = sha512->str();
    if (blake2b) j["blake2b"] = blake2b->str();
    return j;
}

Hashes Hashes::from_json(const nlohmann::json& j) {
    Hashes h;
    if (j.is_array()) {
        for (const auto& item : j) {
            if (item.is_object() && item.contains("name") && item.contains("value")) {
                auto algo = item["name"].get<std::string>();
                auto val = item["value"].get<std::string>();
                if (algo == "md5" && val.size() == 32) h.md5 = SmallString(val);
                else if (algo == "sha256" && val.size() == 64) h.sha256 = SmallString(val);
                else if (algo == "sha384" && val.size() == 96) h.sha384 = SmallString(val);
                else if (algo == "sha512" && val.size() == 128) h.sha512 = SmallString(val);
                else if (algo == "blake2b" && val.size() == 64) h.blake2b = SmallString(val);
            }
        }
        return h;
    }
    if (!j.is_object()) {
        throw HashError{HashError::Kind::InvalidFormat, "Expected JSON object for hashes"};
    }
    if (j.contains("md5") && j["md5"].is_string()) h.md5 = SmallString(j["md5"].get<std::string>());
    if (j.contains("sha256") && j["sha256"].is_string()) h.sha256 = SmallString(j["sha256"].get<std::string>());
    if (j.contains("sha384") && j["sha384"].is_string()) h.sha384 = SmallString(j["sha384"].get<std::string>());
    if (j.contains("sha512") && j["sha512"].is_string()) h.sha512 = SmallString(j["sha512"].get<std::string>());
    if (j.contains("blake2b") && j["blake2b"].is_string()) h.blake2b = SmallString(j["blake2b"].get<std::string>());
    return h;
}

} // namespace yv::pypi
