#include "yv/install_wheel/record.hpp"

#include "yv/fs.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <openssl/evp.h>
#include <sstream>
#include <stdexcept>

namespace yv::install {

// ============================================================================
// RecordEntry
// ============================================================================

RecordEntry RecordEntry::from_bytes(const fs::path& relative_path, std::span<const uint8_t> content) {
    RecordEntry entry;
    entry.path = yv::fs_util::portable_display(relative_path);
    entry.hash = "sha256=" + sha256_base64url(content);
    entry.size = static_cast<uint64_t>(content.size());
    return entry;
}

RecordEntry RecordEntry::from_bytes(const fs::path& relative_path, std::string_view content) {
    return from_bytes(relative_path,
                      std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(content.data()),
                                               content.size()));
}

std::strong_ordering RecordEntry::operator<=>(const RecordEntry& other) const {
    if (auto cmp = path <=> other.path; cmp != 0) return cmp;
    if (auto cmp = hash <=> other.hash; cmp != 0) return cmp;
    return size <=> other.size;
}

// ============================================================================
// Base64URL без padding и OpenSSL EVP хеширование
// ============================================================================

static constexpr char kBase64UrlAlphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

std::string base64url_encode_nopad(std::span<const uint8_t> data) {
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= data.size()) {
        uint32_t v = (static_cast<uint32_t>(data[i]) << 16) |
                     (static_cast<uint32_t>(data[i + 1]) << 8) |
                     static_cast<uint32_t>(data[i + 2]);
        out.push_back(kBase64UrlAlphabet[(v >> 18) & 0x3F]);
        out.push_back(kBase64UrlAlphabet[(v >> 12) & 0x3F]);
        out.push_back(kBase64UrlAlphabet[(v >> 6) & 0x3F]);
        out.push_back(kBase64UrlAlphabet[v & 0x3F]);
        i += 3;
    }
    const size_t rem = data.size() - i;
    if (rem == 1) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        out.push_back(kBase64UrlAlphabet[(v >> 18) & 0x3F]);
        out.push_back(kBase64UrlAlphabet[(v >> 12) & 0x3F]);
    } else if (rem == 2) {
        uint32_t v = (static_cast<uint32_t>(data[i]) << 16) |
                     (static_cast<uint32_t>(data[i + 1]) << 8);
        out.push_back(kBase64UrlAlphabet[(v >> 18) & 0x3F]);
        out.push_back(kBase64UrlAlphabet[(v >> 12) & 0x3F]);
        out.push_back(kBase64UrlAlphabet[(v >> 6) & 0x3F]);
    }
    return out;
}

static int base64url_char_value(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '-') return 62;
    if (c == '_') return 63;
    return -1;
}

std::optional<std::vector<uint8_t>> base64url_decode(std::string_view input) {
    while (!input.empty() && input.back() == '=') {
        input.remove_suffix(1);
    }
    if (input.size() % 4 == 1) {
        return std::nullopt;
    }
    std::vector<uint8_t> out;
    out.reserve((input.size() * 3) / 4);
    uint32_t buffer = 0;
    int bits = 0;
    for (char ch : input) {
        int val = base64url_char_value(static_cast<unsigned char>(ch));
        if (val < 0) return std::nullopt;
        buffer = (buffer << 6) | static_cast<uint32_t>(val);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((buffer >> bits) & 0xFF));
        }
    }
    return out;
}

static std::string evp_digest_base64url(const EVP_MD* md, std::span<const uint8_t> data) {
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) {
        throw std::runtime_error("Failed to allocate OpenSSL EVP_MD_CTX");
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_len = 0;
    bool ok = EVP_DigestInit_ex(ctx, md, nullptr) == 1;
    if (ok && !data.empty()) {
        ok = EVP_DigestUpdate(ctx, data.data(), data.size()) == 1;
    }
    if (ok) {
        ok = EVP_DigestFinal_ex(ctx, digest.data(), &digest_len) == 1;
    }
    EVP_MD_CTX_free(ctx);
    if (!ok) {
        throw std::runtime_error("OpenSSL EVP digest computation failed");
    }
    return base64url_encode_nopad(std::span<const uint8_t>(digest.data(), digest_len));
}

std::string sha256_base64url(std::span<const uint8_t> data) {
    return evp_digest_base64url(EVP_sha256(), data);
}

std::string sha256_base64url(std::string_view data) {
    return evp_digest_base64url(EVP_sha256(),
                                std::span<const uint8_t>(
                                    reinterpret_cast<const uint8_t*>(data.data()), data.size()));
}

std::string sha256_base64url(const std::vector<uint8_t>& data) {
    return sha256_base64url(std::span<const uint8_t>(data.data(), data.size()));
}

std::string sha256_file_base64url(const fs::path& file_path) {
    std::ifstream in(file_path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to open file for hashing: " + file_path.string());
    }
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx || EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1) {
        if (ctx) EVP_MD_CTX_free(ctx);
        throw std::runtime_error("Failed to initialize SHA-256 digest");
    }
    std::array<char, 65536> buf{};
    while (in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        std::streamsize n = in.gcount();
        if (n > 0 && EVP_DigestUpdate(ctx, buf.data(), static_cast<size_t>(n)) != 1) {
            EVP_MD_CTX_free(ctx);
            throw std::runtime_error("SHA-256 update failed");
        }
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_len = 0;
    bool ok = EVP_DigestFinal_ex(ctx, digest.data(), &digest_len) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok) {
        throw std::runtime_error("SHA-256 finalization failed");
    }
    return base64url_encode_nopad(std::span<const uint8_t>(digest.data(), digest_len));
}

std::string format_record_hash(std::span<const uint8_t> data) {
    return "sha256=" + sha256_base64url(data);
}

// ============================================================================
// CSV-парсер и сериализатор RECORD
// ============================================================================

namespace {

/// Разобрать CSV-поля одной логической записи, начиная с позиции `pos`.
/// Поддерживает кавычки с удвоением `""` и экранирование переводов строк внутри кавычек.
bool parse_csv_row(std::string_view input, size_t& pos, std::vector<std::string>& fields) {
    fields.clear();
    if (pos >= input.size()) return false;
    std::string field;
    while (true) {
        field.clear();
        if (pos < input.size() && input[pos] == '"') {
            ++pos; // открывающая кавычка
            bool closed = false;
            while (pos < input.size()) {
                char c = input[pos++];
                if (c == '"') {
                    if (pos < input.size() && input[pos] == '"') {
                        field.push_back('"');
                        ++pos;
                    } else {
                        closed = true;
                        break;
                    }
                } else {
                    field.push_back(c);
                }
            }
            if (!closed) {
                // Незакрытая кавычка: завершаем поле как есть
                fields.push_back(std::move(field));
                return true;
            }
            // Пропустить пробелы до разделителя (если есть)
            while (pos < input.size() && input[pos] != ',' && input[pos] != '\n' && input[pos] != '\r') {
                if (input[pos] != ' ' && input[pos] != '\t') {
                    field.push_back(input[pos]);
                }
                ++pos;
            }
            fields.push_back(std::move(field));
        } else {
            while (pos < input.size() && input[pos] != ',' && input[pos] != '\n' && input[pos] != '\r') {
                field.push_back(input[pos++]);
            }
            fields.push_back(std::move(field));
        }
        if (pos < input.size() && input[pos] == ',') {
            ++pos;
            continue;
        }
        // Конец строки
        if (pos < input.size() && input[pos] == '\r') {
            ++pos;
            if (pos < input.size() && input[pos] == '\n') ++pos;
        } else if (pos < input.size() && input[pos] == '\n') {
            ++pos;
        }
        break;
    }
    return true;
}

std::optional<uint64_t> parse_u64_field(const std::string& s) {
    if (s.empty()) return std::nullopt;
    uint64_t value = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return std::nullopt;
        uint64_t digit = static_cast<uint64_t>(c - '0');
        if (value > (UINT64_MAX - digit) / 10) return std::nullopt;
        value = value * 10 + digit;
    }
    return value;
}

std::string csv_escape_field(std::string_view field) {
    bool needs_quotes = false;
    for (char c : field) {
        if (c == ',' || c == '"' || c == '\n' || c == '\r') {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes) return std::string(field);
    std::string out;
    out.reserve(field.size() + 2);
    out.push_back('"');
    for (char c : field) {
        if (c == '"') out.push_back('"');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::vector<RecordEntry> parse_record_string(std::string_view content, bool normalize_paths) {
    std::vector<RecordEntry> entries;
    size_t pos = 0;
    // Пропустить UTF-8 BOM при наличии
    if (content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF) {
        pos = 3;
    }
    std::vector<std::string> fields;
    while (pos < content.size()) {
        if (!parse_csv_row(content, pos, fields)) break;
        if (fields.empty() || (fields.size() == 1 && fields[0].empty())) continue;

        RecordEntry entry;
        std::string path = fields[0];
        if (normalize_paths) {
            size_t start = 0;
            while (start < path.size() && path[start] == '/') ++start;
            path = path.substr(start);
        }
        entry.path = std::move(path);
        if (fields.size() >= 2 && !fields[1].empty()) {
            entry.hash = fields[1];
        }
        if (fields.size() >= 3 && !fields[2].empty()) {
            entry.size = parse_u64_field(fields[2]);
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

} // namespace

std::vector<RecordEntry> read_record_raw(std::string_view content) {
    return parse_record_string(content, false);
}

std::vector<RecordEntry> read_record_raw(std::istream& in) {
    std::ostringstream oss;
    oss << in.rdbuf();
    return read_record_raw(oss.str());
}

std::vector<RecordEntry> read_record(std::string_view content) {
    return parse_record_string(content, true);
}

std::vector<RecordEntry> read_record(std::istream& in) {
    std::ostringstream oss;
    oss << in.rdbuf();
    return read_record(oss.str());
}

std::vector<RecordEntry> read_record_file(const fs::path& path, bool normalize_paths) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to open RECORD file: " + path.string());
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    return parse_record_string(oss.str(), normalize_paths);
}

void write_record_entries(std::ostream& out, std::vector<RecordEntry> record) {
    std::sort(record.begin(), record.end());
    for (const auto& entry : record) {
        out << csv_escape_field(entry.path) << ',';
        if (entry.hash.has_value()) {
            out << csv_escape_field(*entry.hash);
        }
        out << ',';
        if (entry.size.has_value()) {
            out << *entry.size;
        }
        out << '\n';
    }
}

std::string write_record_entries_to_string(std::vector<RecordEntry> record) {
    std::ostringstream oss;
    write_record_entries(oss, std::move(record));
    return oss.str();
}

void write_record_at(const fs::path& dist_info_dir, std::vector<RecordEntry> record) {
    fs::create_directories(dist_info_dir);
    // Записываем через временный файл в том же каталоге для атомарной замены
    fs::path tmp = yv::fs_util::tempfile_in(dist_info_dir);
    std::string content = write_record_entries_to_string(std::move(record));
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("Failed to create temporary RECORD file: " + tmp.string());
        }
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        if (!out) {
            throw std::runtime_error("Failed to write temporary RECORD file: " + tmp.string());
        }
    }
    fs::path target = dist_info_dir / "RECORD";
    std::error_code ec;
    if (!yv::fs_util::persist_with_retry_sync(tmp, target, 10, &ec)) {
        // Фоллбэк: прямая атомарная перезапись
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        yv::fs_util::write_atomic_sync(target, content, &ec);
        if (ec) {
            throw std::runtime_error("Failed to persist RECORD file: " + target.string() +
                                     ": " + ec.message());
        }
    }
}

void write_record(const fs::path& site_packages,
                  const fs::path& dist_info_name,
                  std::vector<RecordEntry> record) {
    write_record_at(site_packages / dist_info_name, std::move(record));
}

// ============================================================================
// Проверка и восстановление RECORD
// ============================================================================

bool verify_record_entry_hash(const fs::path& file_path, const RecordEntry& entry) {
    if (!entry.hash.has_value() || entry.hash->empty()) {
        return true;
    }
    const std::string& h = *entry.hash;
    auto eq = h.find('=');
    if (eq == std::string::npos || eq + 1 >= h.size()) {
        return false;
    }
    std::string algo = h.substr(0, eq);
    std::string expected = h.substr(eq + 1);

    const EVP_MD* md = nullptr;
    if (algo == "sha256") {
        md = EVP_sha256();
    } else if (algo == "sha384") {
        md = EVP_sha384();
    } else if (algo == "sha512") {
        md = EVP_sha512();
    } else if (algo == "md5") {
        md = EVP_md5();
    } else {
        return false;
    }

    std::ifstream in(file_path, std::ios::binary);
    if (!in) return false;

    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx || EVP_DigestInit_ex(ctx, md, nullptr) != 1) {
        if (ctx) EVP_MD_CTX_free(ctx);
        return false;
    }
    std::array<char, 65536> buf{};
    while (in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        std::streamsize n = in.gcount();
        if (n > 0 && EVP_DigestUpdate(ctx, buf.data(), static_cast<size_t>(n)) != 1) {
            EVP_MD_CTX_free(ctx);
            return false;
        }
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_len = 0;
    bool ok = EVP_DigestFinal_ex(ctx, digest.data(), &digest_len) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok) return false;

    std::string actual = base64url_encode_nopad(std::span<const uint8_t>(digest.data(), digest_len));
    return actual == expected;
}

bool verify_record(const fs::path& site_packages,
                   const std::vector<RecordEntry>& entries,
                   std::vector<std::string>* error_messages) {
    bool all_ok = true;
    for (const auto& entry : entries) {
        if (!entry.hash.has_value()) continue;
        fs::path full = site_packages / fs::path(entry.path);
        std::error_code ec;
        if (!fs::exists(full, ec)) {
            all_ok = false;
            if (error_messages) {
                *error_messages = error_messages->empty()
                    ? ("Missing file listed in RECORD: " + entry.path)
                    : *error_messages;
                error_messages->push_back("Missing file listed in RECORD: " + entry.path);
            }
            continue;
        }
        if (!verify_record_entry_hash(full, entry)) {
            all_ok = false;
            if (error_messages) {
                error_messages->push_back("Hash mismatch for RECORD entry: " + entry.path);
            }
        }
        if (entry.size.has_value()) {
            auto sz = fs::file_size(full, ec);
            if (!ec && sz != *entry.size) {
                all_ok = false;
                if (error_messages) {
                    error_messages->push_back("Size mismatch for RECORD entry: " + entry.path);
                }
            }
        }
    }
    return all_ok;
}

std::vector<RecordEntry> validate_and_heal_record(const fs::path& dist_info_dir,
                                                  const fs::path& site_packages) {
    fs::path record_path = dist_info_dir / "RECORD";
    std::vector<RecordEntry> entries = read_record_file(record_path, true);
    bool dirty = false;

    for (auto& entry : entries) {
        // Строка самого RECORD всегда без хеша и размера
        if (entry.path.size() >= 6 &&
            entry.path.compare(entry.path.size() - 6, 6, "RECORD") == 0 &&
            entry.path.find("RECORD") != std::string::npos) {
            auto slash = entry.path.rfind('/');
            if (slash == std::string::npos || entry.path.substr(slash + 1) == "RECORD") {
                if (entry.hash.has_value() || entry.size.has_value()) {
                    entry.hash.reset();
                    entry.size.reset();
                    dirty = true;
                }
                continue;
            }
        }

        fs::path full = site_packages / fs::path(entry.path);
        std::error_code ec;
        if (!fs::exists(full, ec) || fs::is_directory(full, ec)) {
            continue;
        }
        bool needs_heal = !entry.hash.has_value();
        if (!needs_heal && !verify_record_entry_hash(full, entry)) {
            needs_heal = true;
        }
        uint64_t fsize = fs::file_size(full, ec);
        if (!ec && (!entry.size.has_value() || *entry.size != fsize)) {
            needs_heal = true;
        }
        if (needs_heal) {
            entry.hash = "sha256=" + sha256_file_base64url(full);
            entry.size = fsize;
            dirty = true;
        }
    }

    if (dirty) {
        write_record_at(dist_info_dir, entries);
    }
    return entries;
}

// ============================================================================
// Маркер REQUESTED
// ============================================================================

bool needs_requested_update(const fs::path& dist_info_dir, bool requested) {
    fs::path requested_path = dist_info_dir / "REQUESTED";
    std::error_code ec;
    bool exists = fs::exists(requested_path, ec);
    if (requested && !exists) return true;
    if (!requested && exists) return true;

    // Также проверяем, что запись в RECORD соответствует ожидаемому состоянию
    fs::path record_path = dist_info_dir / "RECORD";
    if (!fs::exists(record_path, ec)) return true;
    auto entries = read_record_file(record_path, true);
    std::string rel = yv::fs_util::portable_display(dist_info_dir.filename() / "REQUESTED");
    bool found_in_record = false;
    for (const auto& e : entries) {
        if (e.path == rel) {
            found_in_record = true;
            if (requested) {
                return !e.hash.has_value() || !e.size.has_value();
            }
            return false;
        }
    }
    return requested ? !found_in_record : found_in_record;
}

bool update_requested_marker(const fs::path& site_packages,
                             const fs::path& dist_info_name,
                             bool requested,
                             std::vector<RecordEntry>& record) {
    if (!needs_requested_update(site_packages / dist_info_name, requested)) {
        return false;
    }
    fs::path dist_info = site_packages / dist_info_name;
    fs::path req_path = dist_info / "REQUESTED";
    std::string rel = yv::fs_util::portable_display(dist_info_name / "REQUESTED");

    // Удалить старую запись REQUESTED из списка
    record.erase(std::remove_if(record.begin(), record.end(),
                                [&](const RecordEntry& e) { return e.path == rel; }),
                 record.end());

    std::error_code ec;
    if (requested) {
        const char* marker = "";
        fs::create_directories(dist_info, ec);
        yv::fs_util::write_atomic_sync(req_path, marker, &ec);
        RecordEntry entry;
        entry.path = rel;
        entry.hash = format_record_hash(std::span<const uint8_t>{});
        entry.size = 0;
        record.push_back(std::move(entry));
    } else {
        fs::remove(req_path, ec);
    }
    return true;
}

} // namespace yv::install
