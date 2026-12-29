#include "yv/extract.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <unordered_map>

namespace yv::extract {

namespace {

// ============================================================================
// Реализация BLAKE3 (официальная спецификация, 32-байтный выход)
// ============================================================================

constexpr uint32_t CHUNK_START = 1u << 0;
constexpr uint32_t CHUNK_END   = 1u << 1;
constexpr uint32_t PARENT      = 1u << 2;
constexpr uint32_t ROOT        = 1u << 3;
constexpr uint32_t DERIVE_KEY_CONTEXT  = 1u << 5;
constexpr uint32_t DERIVE_KEY_MATERIAL = 1u << 6;

constexpr uint32_t IV[8] = {
    0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au,
    0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u
};

constexpr uint8_t MSG_PERMUTATION[16] = {
    2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8
};

inline uint32_t rotr32(uint32_t w, unsigned int c) {
    return (w >> c) | (w << (32 - c));
}

inline uint32_t load32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

inline void store32_le(uint8_t* p, uint32_t w) {
    p[0] = static_cast<uint8_t>(w & 0xffu);
    p[1] = static_cast<uint8_t>((w >> 8) & 0xffu);
    p[2] = static_cast<uint8_t>((w >> 16) & 0xffu);
    p[3] = static_cast<uint8_t>((w >> 24) & 0xffu);
}

inline void g_fn(uint32_t state[16], int a, int b, int c, int d, uint32_t mx, uint32_t my) {
    state[a] = state[a] + state[b] + mx;
    state[d] = rotr32(state[d] ^ state[a], 16);
    state[c] = state[c] + state[d];
    state[b] = rotr32(state[b] ^ state[c], 12);
    state[a] = state[a] + state[b] + my;
    state[d] = rotr32(state[d] ^ state[a], 8);
    state[c] = state[c] + state[d];
    state[b] = rotr32(state[b] ^ state[c], 7);
}

inline void round_fn(uint32_t state[16], const uint32_t m[16]) {
    // Столбцы
    g_fn(state, 0, 4, 8, 12, m[0], m[1]);
    g_fn(state, 1, 5, 9, 13, m[2], m[3]);
    g_fn(state, 2, 6, 10, 14, m[4], m[5]);
    g_fn(state, 3, 7, 11, 15, m[6], m[7]);
    // Диагонали
    g_fn(state, 0, 5, 10, 15, m[8], m[9]);
    g_fn(state, 1, 6, 11, 12, m[10], m[11]);
    g_fn(state, 2, 7, 8, 13, m[12], m[13]);
    g_fn(state, 3, 4, 9, 14, m[14], m[15]);
}

inline void permute(uint32_t m[16]) {
    uint32_t permuted[16];
    for (int i = 0; i < 16; ++i) {
        permuted[i] = m[MSG_PERMUTATION[i]];
    }
    std::memcpy(m, permuted, sizeof(permuted));
}

struct OutputBlock {
    uint32_t input_cv[8];
    uint32_t block_words[16];
    uint64_t counter;
    uint32_t block_len;
    uint32_t flags;
};

OutputBlock compress(
    const uint32_t cv[8],
    const uint32_t block_words[16],
    uint64_t counter,
    uint32_t block_len,
    uint32_t flags) {
    uint32_t state[16];
    for (int i = 0; i < 8; ++i) state[i] = cv[i];
    state[8]  = IV[0];
    state[9]  = IV[1];
    state[10] = IV[2];
    state[11] = IV[3];
    state[12] = static_cast<uint32_t>(counter & 0xffffffffu);
    state[13] = static_cast<uint32_t>((counter >> 32) & 0xffffffffu);
    state[14] = block_len;
    state[15] = flags;

    uint32_t m[16];
    std::memcpy(m, block_words, sizeof(m));

    for (int r = 0; r < 7; ++r) {
        round_fn(state, m);
        if (r < 6) permute(m);
    }

    for (int i = 0; i < 8; ++i) {
        state[i] ^= state[i + 8];
        state[i + 8] ^= cv[i];
    }

    OutputBlock out{};
    std::memcpy(out.input_cv, cv, sizeof(out.input_cv));
    std::memcpy(out.block_words, block_words, sizeof(out.block_words));
    out.counter = counter;
    out.block_len = block_len;
    out.flags = flags;
    return out;
}

// Вычислить 8 слов CV для внутреннего/родительского узла
std::array<uint32_t, 8> output_chaining_value(const OutputBlock& out) {
    uint32_t state[16];
    for (int i = 0; i < 8; ++i) state[i] = out.input_cv[i];
    state[8]  = IV[0];
    state[9]  = IV[1];
    state[10] = IV[2];
    state[11] = IV[3];
    state[12] = static_cast<uint32_t>(out.counter & 0xffffffffu);
    state[13] = static_cast<uint32_t>((out.counter >> 32) & 0xffffffffu);
    state[14] = out.block_len;
    state[15] = out.flags;

    uint32_t m[16];
    std::memcpy(m, out.block_words, sizeof(m));

    for (int r = 0; r < 7; ++r) {
        round_fn(state, m);
        if (r < 6) permute(m);
    }

    std::array<uint32_t, 8> cv{};
    for (int i = 0; i < 8; ++i) {
        cv[i] = state[i] ^ state[i + 8];
    }
    return cv;
}

Blake3Hash output_root_hash(const OutputBlock& out) {
    uint32_t state[16];
    for (int i = 0; i < 8; ++i) state[i] = out.input_cv[i];
    state[8]  = IV[0];
    state[9]  = IV[1];
    state[10] = IV[2];
    state[11] = IV[3];
    state[12] = 0;  // Output block counter для первых 32 байт всегда 0
    state[13] = 0;
    state[14] = out.block_len;
    state[15] = out.flags | ROOT;

    uint32_t m[16];
    std::memcpy(m, out.block_words, sizeof(m));

    for (int r = 0; r < 7; ++r) {
        round_fn(state, m);
        if (r < 6) permute(m);
    }

    Blake3Hash hash{};
    for (int i = 0; i < 8; ++i) {
        uint32_t word = state[i] ^ state[i + 8];
        store32_le(hash.data() + i * 4, word);
    }
    return hash;
}

OutputBlock parent_output(
    const std::array<uint32_t, 8>& left_cv,
    const std::array<uint32_t, 8>& right_cv,
    const std::array<uint32_t, 8>& key,
    uint32_t flags) {
    uint32_t block_words[16];
    std::memcpy(block_words, left_cv.data(), 32);
    std::memcpy(block_words + 8, right_cv.data(), 32);
    return compress(key.data(), block_words, 0, 64, flags | PARENT);
}

class Blake3Hasher {
public:
    explicit Blake3Hasher(const std::array<uint32_t, 8>& key, uint32_t flags)
        : key_(key), flags_(flags), chunk_(key, 0, flags) {}

    static Blake3Hasher new_standard() {
        std::array<uint32_t, 8> key{};
        std::memcpy(key.data(), IV, sizeof(IV));
        return Blake3Hasher(key, 0);
    }

    static Blake3Hasher new_derive_key_context() {
        std::array<uint32_t, 8> key{};
        std::memcpy(key.data(), IV, sizeof(IV));
        return Blake3Hasher(key, DERIVE_KEY_CONTEXT);
    }

    void update(const uint8_t* data, std::size_t len) {
        while (len > 0) {
            if (chunk_.buf_len == 1024) {
                auto chunk_cv = output_chaining_value(chunk_.output());
                uint64_t total_chunks = chunk_.chunk_counter + 1;
                add_chunk_cv(chunk_cv, total_chunks);
                chunk_ = ChunkState(key_, total_chunks, flags_);
            }
            std::size_t want = 1024 - chunk_.buf_len;
            std::size_t take = std::min(len, want);
            chunk_.update(data, take);
            data += take;
            len -= take;
        }
    }

    Blake3Hash finalize() const {
        OutputBlock output = chunk_.output();
        std::size_t remaining = cv_stack_len_;
        while (remaining > 0) {
            remaining--;
            auto right = output_chaining_value(output);
            output = parent_output(cv_stack_[remaining], right, key_, flags_);
        }
        return output_root_hash(output);
    }

private:
    struct ChunkState {
        std::array<uint32_t, 8> cv;
        uint64_t chunk_counter;
        std::array<uint8_t, 64> buf{};
        std::size_t buf_len{0};
        std::size_t blocks_compressed{0};
        uint32_t flags;

        ChunkState(const std::array<uint32_t, 8>& key, uint64_t counter, uint32_t f)
            : cv(key), chunk_counter(counter), flags(f) {}

        void update(const uint8_t* data, std::size_t len) {
            while (len > 0) {
                if (buf_len == 64) {
                    uint32_t block_words[16];
                    for (int i = 0; i < 16; ++i) {
                        block_words[i] = load32_le(buf.data() + i * 4);
                    }
                    uint32_t block_flags = flags | (blocks_compressed == 0 ? CHUNK_START : 0);
                    auto out = compress(cv.data(), block_words, chunk_counter, 64, block_flags);
                    cv = output_chaining_value(out);
                    blocks_compressed++;
                    buf_len = 0;
                }
                std::size_t take = std::min(len, std::size_t(64 - buf_len));
                std::memcpy(buf.data() + buf_len, data, take);
                buf_len += take;
                data += take;
                len -= take;
            }
        }

        OutputBlock output() const {
            std::array<uint8_t, 64> block{};
            std::memcpy(block.data(), buf.data(), buf_len);
            uint32_t block_words[16];
            for (int i = 0; i < 16; ++i) {
                block_words[i] = load32_le(block.data() + i * 4);
            }
            uint32_t block_flags = flags
                                 | (blocks_compressed == 0 ? CHUNK_START : 0)
                                 | CHUNK_END;
            return compress(cv.data(), block_words, chunk_counter, static_cast<uint32_t>(buf_len), block_flags);
        }
    };

    void add_chunk_cv(std::array<uint32_t, 8> new_cv, uint64_t total_chunks) {
        while ((total_chunks & 1) == 0 && cv_stack_len_ > 0) {
            cv_stack_len_--;
            auto left = cv_stack_[cv_stack_len_];
            new_cv = output_chaining_value(parent_output(left, new_cv, key_, flags_));
            total_chunks >>= 1;
        }
        cv_stack_[cv_stack_len_++] = new_cv;
    }

    std::array<uint32_t, 8> key_;
    uint32_t flags_;
    ChunkState chunk_;
    std::array<std::array<uint32_t, 8>, 54> cv_stack_{};
    std::size_t cv_stack_len_{0};
};

// ============================================================================
// Хеширование дерева каталогов на диске с обнаружением циклов симлинков
// ============================================================================

struct SymlinkSeenList {
    std::vector<fs::path> canonical_paths;
};

fs::path canonical_path_to_symlink(const fs::path& symlink_path) {
    fs::path parent = symlink_path.parent_path();
    if (parent.empty()) parent = ".";
    std::error_code ec;
    auto canonical_parent = fs::canonical(parent, ec);
    if (ec) {
        throw ExtractError(ExtractError::Kind::DirectoryHash,
                           "Failed to canonicalize parent of symlink: " + symlink_path.string());
    }
    return canonical_parent / symlink_path.filename();
}

Blake3Hash dirhash_path_inner(const fs::path& path, SymlinkSeenList& seen);

Blake3Hash hash_directory_entries(const std::vector<std::pair<std::string, Blake3Hash>>& entries) {
    Blake3Hasher ctx_hasher = Blake3Hasher::new_derive_key_context();
    constexpr std::string_view kContext = "directory";
    ctx_hasher.update(reinterpret_cast<const uint8_t*>(kContext.data()), kContext.size());
    Blake3Hash ctx_key = ctx_hasher.finalize();

    std::array<uint32_t, 8> key_words{};
    for (int i = 0; i < 8; ++i) {
        key_words[i] = load32_le(ctx_key.data() + i * 4);
    }

    Blake3Hasher data_hasher(key_words, DERIVE_KEY_MATERIAL);
    for (const auto& [name, hash] : entries) {
        data_hasher.update(reinterpret_cast<const uint8_t*>(name.data()), name.size());
        uint8_t term = 0xffu;
        data_hasher.update(&term, 1);
        data_hasher.update(hash.data(), hash.size());
    }
    return data_hasher.finalize();
}

Blake3Hash dirhash_path_inner_resolved(const fs::path& path, SymlinkSeenList& seen) {
    std::error_code ec;
    auto status = fs::status(path, ec);
    if (ec) {
        throw ExtractError(ExtractError::Kind::Io,
                           "Failed to stat path for dirhash: " + path.string());
    }
    if (fs::is_directory(status)) {
        std::vector<std::pair<std::string, fs::path>> contents;
        fs::directory_iterator it(path, ec);
        if (ec) {
            throw ExtractError(ExtractError::Kind::Io,
                               "Failed to read directory for dirhash: " + path.string());
        }
        for (const auto& entry : it) {
            std::string name = entry.path().filename().string();
            if (name.empty()) {
                throw ExtractError(ExtractError::Kind::DirectoryHash,
                                   "Invalid path for directory hashing");
            }
            contents.emplace_back(std::move(name), entry.path());
        }
        std::sort(contents.begin(), contents.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });

        std::vector<std::pair<std::string, Blake3Hash>> hashes;
        hashes.reserve(contents.size());
        for (const auto& [name, entry_path] : contents) {
            hashes.emplace_back(name, dirhash_path_inner(entry_path, seen));
        }
        return hash_directory_entries(hashes);
    }
    // Обычный файл: потоковый BLAKE3
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw ExtractError(ExtractError::Kind::Io,
                           "Failed to open file for dirhash: " + path.string());
    }
    auto hasher = Blake3Hasher::new_standard();
    std::array<uint8_t, 65536> buf{};
    while (in) {
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        std::streamsize n = in.gcount();
        if (n > 0) {
            hasher.update(buf.data(), static_cast<std::size_t>(n));
        }
    }
    return hasher.finalize();
}

Blake3Hash dirhash_path_inner(const fs::path& path, SymlinkSeenList& seen) {
    std::error_code ec;
    auto st = fs::symlink_status(path, ec);
    if (ec) {
        throw ExtractError(ExtractError::Kind::Io,
                           "Failed to inspect path for dirhash: " + path.string());
    }
    if (fs::is_symlink(st)) {
        fs::path canon = canonical_path_to_symlink(path);
        for (const auto& prev : seen.canonical_paths) {
            if (prev == canon) {
                throw ExtractError(ExtractError::Kind::DirectoryHash,
                                   "Encountered a symlink cycle while hashing a directory");
            }
        }
        seen.canonical_paths.push_back(canon);
        auto res = dirhash_path_inner_resolved(path, seen);
        seen.canonical_paths.pop_back();
        return res;
    }
    return dirhash_path_inner_resolved(path, seen);
}

} // namespace

// === Публичный API BLAKE3 ===

Blake3Hash blake3_hash(const void* data, std::size_t len) {
    auto hasher = Blake3Hasher::new_standard();
    if (len > 0) {
        hasher.update(static_cast<const uint8_t*>(data), len);
    }
    return hasher.finalize();
}

Blake3Hash blake3_hash(std::string_view data) {
    return blake3_hash(data.data(), data.size());
}

Blake3Hash blake3_derive_key(std::string_view context, const void* data, std::size_t len) {
    Blake3Hasher ctx_hasher = Blake3Hasher::new_derive_key_context();
    ctx_hasher.update(reinterpret_cast<const uint8_t*>(context.data()), context.size());
    Blake3Hash ctx_key = ctx_hasher.finalize();

    std::array<uint32_t, 8> key_words{};
    for (int i = 0; i < 8; ++i) {
        key_words[i] = load32_le(ctx_key.data() + i * 4);
    }

    Blake3Hasher data_hasher(key_words, DERIVE_KEY_MATERIAL);
    if (len > 0) {
        data_hasher.update(static_cast<const uint8_t*>(data), len);
    }
    return data_hasher.finalize();
}

Blake3Hash blake3_derive_key(std::string_view context, std::string_view data) {
    return blake3_derive_key(context, data.data(), data.size());
}

std::string blake3_to_hex(const Blake3Hash& hash) {
    return bytes_to_hex(hash.data(), hash.size());
}

// === Blake3StreamingHasher (публичная обёртка над внутренним Blake3Hasher) ===

struct Blake3StreamingHasher::Impl {
    Blake3Hasher hasher{Blake3Hasher::new_standard()};
};

Blake3StreamingHasher::Blake3StreamingHasher()
    : impl_(std::make_unique<Impl>()) {}

Blake3StreamingHasher::~Blake3StreamingHasher() = default;
Blake3StreamingHasher::Blake3StreamingHasher(Blake3StreamingHasher&& other) noexcept = default;
Blake3StreamingHasher& Blake3StreamingHasher::operator=(Blake3StreamingHasher&& other) noexcept = default;

void Blake3StreamingHasher::update(const void* data, std::size_t len) {
    if (len > 0) {
        impl_->hasher.update(static_cast<const uint8_t*>(data), len);
    }
}

Blake3Hash Blake3StreamingHasher::finalize() {
    return impl_->hasher.finalize();
}

// === Нормализация путей dirhash (паритет с uv-extract/src/dirhash.rs) ===

std::string normalize_dirhash_path(std::string_view path) {
    if (path.empty() || path.front() == '/') {
        throw ExtractError(ExtractError::Kind::DirectoryHash,
                           "Invalid path for directory hashing: " + std::string(path));
    }
    // Обрезаем ведущие "./" и завершающие '/'
    while (path.size() >= 2 && path.substr(0, 2) == "./") {
        path.remove_prefix(2);
    }
    while (!path.empty() && path.back() == '/') {
        path.remove_suffix(1);
    }
    if (path.empty()) {
        throw ExtractError(ExtractError::Kind::DirectoryHash,
                           "Invalid path for directory hashing");
    }

    // Быстрый путь: нет пустых компонентов, '.', '..'
    bool needs_norm = false;
    {
        std::size_t start = 0;
        while (true) {
            std::size_t slash = path.find('/', start);
            std::string_view comp = (slash == std::string_view::npos)
                ? path.substr(start)
                : path.substr(start, slash - start);
            if (comp.empty() || comp == "." || comp == "..") {
                needs_norm = true;
                break;
            }
            if (slash == std::string_view::npos) break;
            start = slash + 1;
        }
    }
    if (!needs_norm) {
        return std::string(path);
    }

    std::vector<std::string_view> components;
    std::size_t start = 0;
    while (start <= path.size()) {
        std::size_t slash = path.find('/', start);
        std::string_view comp = (slash == std::string_view::npos)
            ? path.substr(start)
            : path.substr(start, slash - start);
        if (comp.empty() || comp == ".") {
            // пропуск
        } else if (comp == "..") {
            if (components.empty()) {
                throw ExtractError(ExtractError::Kind::DirectoryHash,
                                   "Invalid path for directory hashing: " + std::string(path));
            }
            components.pop_back();
        } else {
            components.push_back(comp);
        }
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    if (components.empty()) {
        throw ExtractError(ExtractError::Kind::DirectoryHash,
                           "Invalid path for directory hashing: " + std::string(path));
    }
    std::string out;
    for (std::size_t i = 0; i < components.size(); ++i) {
        if (i > 0) out.push_back('/');
        out.append(components[i]);
    }
    return out;
}

// === DirhashTree ===

DirhashTree* DirhashTree::ensure_dir_component(const std::string& component, std::string_view full_path) {
    auto it = _entries.find(component);
    if (it != _entries.end()) {
        if (!it->second.is_dir) {
            throw ExtractError(ExtractError::Kind::DirectoryHash,
                               "Archive path is used as both a file and a directory: " + std::string(full_path));
        }
        return it->second.dir.get();
    }
    Entry e;
    e.is_dir = true;
    e.dir = std::make_shared<DirhashTree>();
    auto* ptr = e.dir.get();
    _entries.emplace(component, std::move(e));
    return ptr;
}

void DirhashTree::add_file(std::string_view path, const Blake3Hash& hash) {
    std::string norm = normalize_dirhash_path(path);
    std::size_t slash = norm.find('/');
    if (slash != std::string::npos) {
        std::string comp = norm.substr(0, slash);
        DirhashTree* sub = ensure_dir_component(comp, path);
        sub->add_file(norm.substr(slash + 1), hash);
        return;
    }
    auto it = _entries.find(norm);
    if (it != _entries.end()) {
        if (it->second.is_dir) {
            throw ExtractError(ExtractError::Kind::DirectoryHash,
                               "Archive path is used as both a file and a directory: " + std::string(path));
        }
        throw ExtractError(ExtractError::Kind::DirectoryHash,
                           "Archive contains duplicate entries for path: " + std::string(path));
    }
    Entry e;
    e.is_dir = false;
    e.file_hash = hash;
    _entries.emplace(norm, std::move(e));
}

void DirhashTree::update_file(std::string_view path, const Blake3Hash& hash) {
    std::string norm = normalize_dirhash_path(path);
    std::size_t slash = norm.find('/');
    if (slash != std::string::npos) {
        std::string comp = norm.substr(0, slash);
        DirhashTree* sub = ensure_dir_component(comp, path);
        sub->update_file(norm.substr(slash + 1), hash);
        return;
    }
    auto it = _entries.find(norm);
    if (it != _entries.end()) {
        if (it->second.is_dir) {
            throw ExtractError(ExtractError::Kind::DirectoryHash,
                               "Archive path is used as both a file and a directory: " + std::string(path));
        }
        it->second.file_hash = hash;
        return;
    }
    Entry e;
    e.is_dir = false;
    e.file_hash = hash;
    _entries.emplace(norm, std::move(e));
}

void DirhashTree::add_empty_dir(std::string_view path) {
    std::string norm = normalize_dirhash_path(path);
    std::size_t slash = norm.find('/');
    if (slash != std::string::npos) {
        std::string comp = norm.substr(0, slash);
        DirhashTree* sub = ensure_dir_component(comp, path);
        sub->add_empty_dir(norm.substr(slash + 1));
        return;
    }
    auto it = _entries.find(norm);
    if (it != _entries.end()) {
        if (!it->second.is_dir) {
            throw ExtractError(ExtractError::Kind::DirectoryHash,
                               "Archive path is used as both a file and a directory: " + std::string(path));
        }
        return;  // уже существует
    }
    Entry e;
    e.is_dir = true;
    e.dir = std::make_shared<DirhashTree>();
    _entries.emplace(norm, std::move(e));
}

std::vector<std::string> DirhashTree::directories() const {
    std::vector<std::string> out;
    for (const auto& [name, entry] : _entries) {
        if (entry.is_dir) out.push_back(name);
    }
    return out;
}

Blake3Hash DirhashTree::hash() const {
    std::vector<std::pair<std::string, Blake3Hash>> entries;
    entries.reserve(_entries.size());
    for (const auto& [name, entry] : _entries) {
        Blake3Hash h = entry.is_dir ? entry.dir->hash() : entry.file_hash;
        entries.emplace_back(name, h);
    }
    // _entries — std::map, уже упорядочен по UTF-8 байтам (std::string::operator<)
    return hash_directory_entries(entries);
}

Blake3Hash dirhash_path(const fs::path& path) {
    SymlinkSeenList seen;
    return dirhash_path_inner(path, seen);
}

} // namespace yv::extract
