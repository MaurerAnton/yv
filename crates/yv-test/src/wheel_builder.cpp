#include "yv/wheel_builder.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include <openssl/evp.h>
#include <zlib.h>

namespace yv::test_util {

// ============================================================
// Хеширование SHA-256 и base64url (OpenSSL::Crypto + ZLIB)
// ============================================================

std::vector<std::uint8_t> sha256_bytes(const std::uint8_t* data, std::size_t size) {
    std::vector<std::uint8_t> digest(32);
    unsigned int digest_len = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) {
        throw std::runtime_error("sha256_bytes: EVP_MD_CTX_new failed");
    }
    const bool ok = EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 &&
                    (size == 0 || EVP_DigestUpdate(ctx, data, size) == 1) &&
                    EVP_DigestFinal_ex(ctx, digest.data(), &digest_len) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok || digest_len != 32) {
        throw std::runtime_error("sha256_bytes: OpenSSL digest failed");
    }
    return digest;
}

std::vector<std::uint8_t> sha256_bytes(const std::vector<std::uint8_t>& data) {
    return sha256_bytes(data.data(), data.size());
}

std::vector<std::uint8_t> sha256_bytes(std::string_view data) {
    return sha256_bytes(reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
}

std::string sha256_hex(const std::uint8_t* data, std::size_t size) {
    const auto digest = sha256_bytes(data, size);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (std::uint8_t b : digest) {
        out.push_back(kHex[(b >> 4) & 0x0F]);
        out.push_back(kHex[b & 0x0F]);
    }
    return out;
}

std::string sha256_hex(const std::vector<std::uint8_t>& data) {
    return sha256_hex(data.data(), data.size());
}

std::string sha256_hex(std::string_view data) {
    return sha256_hex(reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
}

std::string base64url_encode(const std::uint8_t* data, std::size_t size) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve(((size + 2) / 3) * 4);
    std::size_t i = 0;
    while (i + 2 < size) {
        const std::uint32_t triple =
            (static_cast<std::uint32_t>(data[i]) << 16) |
            (static_cast<std::uint32_t>(data[i + 1]) << 8) |
            static_cast<std::uint32_t>(data[i + 2]);
        out.push_back(kAlphabet[(triple >> 18) & 0x3F]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3F]);
        out.push_back(kAlphabet[(triple >> 6) & 0x3F]);
        out.push_back(kAlphabet[triple & 0x3F]);
        i += 3;
    }
    const std::size_t rem = size - i;
    if (rem == 1) {
        const std::uint32_t v = static_cast<std::uint32_t>(data[i]) << 16;
        out.push_back(kAlphabet[(v >> 18) & 0x3F]);
        out.push_back(kAlphabet[(v >> 12) & 0x3F]);
    } else if (rem == 2) {
        const std::uint32_t v =
            (static_cast<std::uint32_t>(data[i]) << 16) |
            (static_cast<std::uint32_t>(data[i + 1]) << 8);
        out.push_back(kAlphabet[(v >> 18) & 0x3F]);
        out.push_back(kAlphabet[(v >> 12) & 0x3F]);
        out.push_back(kAlphabet[(v >> 6) & 0x3F]);
    }
    return out;
}

std::string base64url_encode(const std::vector<std::uint8_t>& data) {
    return base64url_encode(data.data(), data.size());
}

// ============================================================
// Вспомогательные функции ZIP-сериализации
// ============================================================

namespace {

std::string normalize_with_sep(std::string_view name, char sep) {
    std::string out;
    out.reserve(name.size());
    bool prev_sep = false;
    for (unsigned char c : name) {
        if (c == '-' || c == '_' || c == '.') {
            if (!prev_sep) {
                out.push_back(sep);
                prev_sep = true;
            }
        } else {
            out.push_back(static_cast<char>(std::tolower(c)));
            prev_sep = false;
        }
    }
    return out;
}

void append_le16(std::vector<std::uint8_t>& buf, std::uint16_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
}

void append_le32(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFF));
}

std::uint32_t compute_crc32(std::string_view data) {
    uLong crc = ::crc32(0L, Z_NULL, 0);
    if (!data.empty()) {
        crc = ::crc32(crc, reinterpret_cast<const Bytef*>(data.data()),
                      static_cast<uInt>(data.size()));
    }
    return static_cast<std::uint32_t>(crc);
}

} // namespace

std::string normalize_wheel_name(std::string_view name) {
    return normalize_with_sep(name, '_');
}

// ============================================================
// WheelBuilder
// ============================================================

WheelBuilder::WheelBuilder(std::string name, std::string version)
    : name_(std::move(name)), version_(std::move(version)) {}

WheelBuilder& WheelBuilder::set_name(std::string name) {
    name_ = std::move(name);
    return *this;
}

WheelBuilder& WheelBuilder::set_version(std::string version) {
    version_ = std::move(version);
    return *this;
}

WheelBuilder& WheelBuilder::set_summary(std::string summary) {
    summary_ = std::move(summary);
    return *this;
}

WheelBuilder& WheelBuilder::set_requires_python(std::string spec) {
    requires_python_ = std::move(spec);
    return *this;
}

WheelBuilder& WheelBuilder::set_metadata_version(std::string ver) {
    metadata_version_ = std::move(ver);
    return *this;
}

WheelBuilder& WheelBuilder::set_description(std::string desc) {
    description_ = std::move(desc);
    return *this;
}

WheelBuilder& WheelBuilder::set_license(std::string lic) {
    license_ = std::move(lic);
    return *this;
}

WheelBuilder& WheelBuilder::set_wheel_tag(std::string tag) {
    wheel_tag_ = std::move(tag);
    return *this;
}

WheelBuilder& WheelBuilder::set_root_is_purelib(bool purelib) {
    root_is_purelib_ = purelib;
    return *this;
}

WheelBuilder& WheelBuilder::set_generator(std::string generator) {
    generator_ = std::move(generator);
    return *this;
}

WheelBuilder& WheelBuilder::add_requires_dist(std::string requirement) {
    requires_dist_.push_back(std::move(requirement));
    return *this;
}

WheelBuilder& WheelBuilder::add_provides_extra(std::string extra) {
    provides_extra_.push_back(std::move(extra));
    return *this;
}

WheelBuilder& WheelBuilder::add_classifier(std::string classifier) {
    classifiers_.push_back(std::move(classifier));
    return *this;
}

WheelBuilder& WheelBuilder::add_file(const std::string& rel_path, std::string_view content) {
    entries_[rel_path] = std::string(content);
    return *this;
}

WheelBuilder& WheelBuilder::add_module(const std::string& module_name, std::string_view code) {
    // Не дублируем суффикс `.py`, если имя уже оканчивается на `.py`.
    std::string filename = module_name.ends_with(".py") ? module_name : (module_name + ".py");
    entries_[filename] = std::string(code);
    return *this;
}

WheelBuilder& WheelBuilder::add_package(const std::string& pkg_name, std::string_view init_code) {
    entries_[pkg_name + "/__init__.py"] = std::string(init_code);
    return *this;
}

WheelBuilder& WheelBuilder::add_entry_point(const std::string& group, const std::string& script_name,
                                            const std::string& target) {
    entry_points_[group].emplace_back(script_name, target);
    return *this;
}

WheelBuilder& WheelBuilder::add_console_script(const std::string& script_name,
                                               const std::string& module, const std::string& func,
                                               const std::string& extra) {
    std::string target = func.empty() ? module : (module + ":" + func);
    if (!extra.empty()) {
        target += " [" + extra + "]";
    }
    return add_entry_point("console_scripts", script_name, target);
}

WheelBuilder& WheelBuilder::add_gui_script(const std::string& script_name,
                                           const std::string& module, const std::string& func,
                                           const std::string& extra) {
    std::string target = func.empty() ? module : (module + ":" + func);
    if (!extra.empty()) {
        target += " [" + extra + "]";
    }
    return add_entry_point("gui_scripts", script_name, target);
}

WheelBuilder& WheelBuilder::add_data_script(const std::string& rel_name, std::string_view content) {
    entries_[data_dir() + "/scripts/" + rel_name] = std::string(content);
    return *this;
}

WheelBuilder& WheelBuilder::add_data_file(const std::string& rel_path, std::string_view content) {
    entries_[data_dir() + "/data/" + rel_path] = std::string(content);
    return *this;
}

WheelBuilder& WheelBuilder::add_headers_file(const std::string& rel_path,
                                             std::string_view content) {
    entries_[data_dir() + "/headers/" + rel_path] = std::string(content);
    return *this;
}

WheelBuilder& WheelBuilder::add_purelib_file(const std::string& rel_path,
                                             std::string_view content) {
    entries_[data_dir() + "/purelib/" + rel_path] = std::string(content);
    return *this;
}

WheelBuilder& WheelBuilder::add_platlib_file(const std::string& rel_path,
                                             std::string_view content) {
    entries_[data_dir() + "/platlib/" + rel_path] = std::string(content);
    return *this;
}

std::string WheelBuilder::normalized_name() const {
    return normalize_wheel_name(name_);
}

std::string WheelBuilder::dist_info_dir() const {
    return normalized_name() + "-" + version_ + ".dist-info";
}

std::string WheelBuilder::data_dir() const {
    return normalized_name() + "-" + version_ + ".data";
}

std::string WheelBuilder::wheel_filename() const {
    return normalized_name() + "-" + version_ + "-" + wheel_tag_ + ".whl";
}

std::string WheelBuilder::build_metadata() const {
    std::ostringstream out;
    out << "Metadata-Version: " << metadata_version_ << "\n";
    out << "Name: " << name_ << "\n";
    out << "Version: " << version_ << "\n";
    if (!summary_.empty()) {
        out << "Summary: " << summary_ << "\n";
    }
    if (!requires_python_.empty()) {
        out << "Requires-Python: " << requires_python_ << "\n";
    }
    if (!license_.empty()) {
        out << "License: " << license_ << "\n";
    }
    for (const auto& classifier : classifiers_) {
        out << "Classifier: " << classifier << "\n";
    }
    for (const auto& req : requires_dist_) {
        out << "Requires-Dist: " << req << "\n";
    }
    for (const auto& extra : provides_extra_) {
        out << "Provides-Extra: " << extra << "\n";
    }
    if (!description_.empty()) {
        out << "Description-Content-Type: text/plain\n\n";
        out << description_;
        if (description_.back() != '\n') {
            out << "\n";
        }
    } else {
        out << "\n";
    }
    return out.str();
}

std::string WheelBuilder::build_wheel_file() const {
    std::ostringstream out;
    out << "Wheel-Version: 1.0\n";
    out << "Generator: " << generator_ << "\n";
    out << "Root-Is-Purelib: " << (root_is_purelib_ ? "true" : "false") << "\n";
    // Поддерживаем тег или список тегов через точку/запятую, если задано несколько.
    if (wheel_tag_.find(',') != std::string::npos) {
        std::stringstream ss(wheel_tag_);
        std::string tag;
        while (std::getline(ss, tag, ',')) {
            // Обрезаем пробелы по краям тега.
            while (!tag.empty() && std::isspace(static_cast<unsigned char>(tag.front()))) {
                tag.erase(tag.begin());
            }
            while (!tag.empty() && std::isspace(static_cast<unsigned char>(tag.back()))) {
                tag.pop_back();
            }
            if (!tag.empty()) {
                out << "Tag: " << tag << "\n";
            }
        }
    } else {
        out << "Tag: " << wheel_tag_ << "\n";
    }
    return out.str();
}

std::string WheelBuilder::build_entry_points() const {
    if (entry_points_.empty()) {
        return {};
    }
    std::ostringstream out;
    bool first_group = true;
    for (const auto& [group, items] : entry_points_) {
        if (items.empty()) {
            continue;
        }
        if (!first_group) {
            out << "\n";
        }
        first_group = false;
        out << "[" << group << "]\n";
        for (const auto& [script_name, target] : items) {
            out << script_name << " = " << target << "\n";
        }
    }
    return out.str();
}

std::vector<std::string> WheelBuilder::file_list() const {
    std::vector<std::string> paths;
    paths.reserve(entries_.size() + 4);
    for (const auto& [path, _] : entries_) {
        paths.push_back(path);
    }
    const std::string di = dist_info_dir();
    paths.push_back(di + "/METADATA");
    paths.push_back(di + "/WHEEL");
    if (!build_entry_points().empty()) {
        paths.push_back(di + "/entry_points.txt");
    }
    paths.push_back(di + "/RECORD");
    return paths;
}

std::optional<std::string> WheelBuilder::read_entry(const std::string& archive_path) const {
    if (const auto it = entries_.find(archive_path); it != entries_.end()) {
        return it->second;
    }
    const std::string di = dist_info_dir();
    if (archive_path == di + "/METADATA") {
        return build_metadata();
    }
    if (archive_path == di + "/WHEEL") {
        return build_wheel_file();
    }
    if (archive_path == di + "/entry_points.txt") {
        const auto ep = build_entry_points();
        if (!ep.empty()) {
            return ep;
        }
        return std::nullopt;
    }
    if (archive_path == di + "/RECORD") {
        return build_record();
    }
    return std::nullopt;
}

std::string WheelBuilder::build_record() const {
    std::ostringstream out;
    auto emit_row = [&out](const std::string& path, std::string_view content) {
        out << path << ",sha256=" << base64url_encode(sha256_bytes(content)) << "," << content.size()
            << "\n";
    };

    for (const auto& [path, content] : entries_) {
        emit_row(path, content);
    }
    const std::string di = dist_info_dir();
    emit_row(di + "/METADATA", build_metadata());
    emit_row(di + "/WHEEL", build_wheel_file());
    const std::string ep = build_entry_points();
    if (!ep.empty()) {
        emit_row(di + "/entry_points.txt", ep);
    }
    // Сам файл RECORD не содержит собственного хеша и размера по PEP 427.
    out << di << "/RECORD,,\n";
    return out.str();
}

std::vector<std::uint8_t> WheelBuilder::build() const {
    const std::string di = dist_info_dir();

    // Формируем все файлы архива (сортируем по пути для детерминизма).
    std::map<std::string, std::string> archive;
    for (const auto& [path, content] : entries_) {
        archive[path] = content;
    }
    archive[di + "/METADATA"] = build_metadata();
    archive[di + "/WHEEL"] = build_wheel_file();
    const std::string ep = build_entry_points();
    if (!ep.empty()) {
        archive[di + "/entry_points.txt"] = ep;
    }
    archive[di + "/RECORD"] = build_record();

    std::vector<std::uint8_t> zip;
    zip.reserve(4096);

    struct CentralEntry {
        std::string name;
        std::uint32_t crc;
        std::uint32_t size;
        std::uint32_t offset;
    };
    std::vector<CentralEntry> central;
    central.reserve(archive.size());

    // Фиксированная дата 1980-01-01 для детерминированной сборки.
    constexpr std::uint16_t kDosTime = 0;
    constexpr std::uint16_t kDosDate = 0x0021;
    constexpr std::uint16_t kFlagsUtf8 = 0x0800;

    for (const auto& [path, content] : archive) {
        const std::uint32_t offset = static_cast<std::uint32_t>(zip.size());
        const std::uint32_t crc = compute_crc32(content);
        const std::uint32_t size = static_cast<std::uint32_t>(content.size());
        const std::uint16_t name_len = static_cast<std::uint16_t>(path.size());

        // Local File Header (30 байт + имя).
        append_le32(zip, 0x04034b50u);
        append_le16(zip, 20);            // version needed to extract (2.0)
        append_le16(zip, kFlagsUtf8);    // general purpose bit flag (UTF-8)
        append_le16(zip, 0);             // compression method: STORED
        append_le16(zip, kDosTime);      // last mod file time
        append_le16(zip, kDosDate);      // last mod file date
        append_le32(zip, crc);           // crc-32
        append_le32(zip, size);          // compressed size
        append_le32(zip, size);          // uncompressed size
        append_le16(zip, name_len);      // file name length
        append_le16(zip, 0);             // extra field length
        zip.insert(zip.end(), path.begin(), path.end());
        zip.insert(zip.end(), content.begin(), content.end());

        central.push_back(CentralEntry{path, crc, size, offset});
    }

    const std::uint32_t cd_offset = static_cast<std::uint32_t>(zip.size());
    for (const auto& entry : central) {
        const std::uint16_t name_len = static_cast<std::uint16_t>(entry.name.size());
        // Central Directory File Header (46 байт + имя).
        append_le32(zip, 0x02014b50u);
        append_le16(zip, (3u << 8) | 20u); // version made by: UNIX + 2.0
        append_le16(zip, 20);              // version needed to extract
        append_le16(zip, kFlagsUtf8);      // general purpose bit flag
        append_le16(zip, 0);               // compression method: STORED
        append_le16(zip, kDosTime);        // last mod file time
        append_le16(zip, kDosDate);        // last mod file date
        append_le32(zip, entry.crc);       // crc-32
        append_le32(zip, entry.size);      // compressed size
        append_le32(zip, entry.size);      // uncompressed size
        append_le16(zip, name_len);        // file name length
        append_le16(zip, 0);               // extra field length
        append_le16(zip, 0);               // file comment length
        append_le16(zip, 0);               // disk number start
        append_le16(zip, 0);               // internal file attributes
        append_le32(zip, (0100644u << 16)); // external file attributes: rw-r--r--
        append_le32(zip, entry.offset);    // relative offset of local header
        zip.insert(zip.end(), entry.name.begin(), entry.name.end());
    }

    const std::uint32_t cd_size = static_cast<std::uint32_t>(zip.size()) - cd_offset;
    const std::uint16_t entry_count = static_cast<std::uint16_t>(central.size());

    // End of Central Directory Record (22 байта).
    append_le32(zip, 0x06054b50u);
    append_le16(zip, 0);          // number of this disk
    append_le16(zip, 0);          // disk where central directory starts
    append_le16(zip, entry_count);
    append_le16(zip, entry_count);
    append_le32(zip, cd_size);
    append_le32(zip, cd_offset);
    append_le16(zip, 0);          // comment length

    return zip;
}

std::filesystem::path WheelBuilder::write_to(const std::filesystem::path& path) const {
    if (!path.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const auto bytes = build();
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        throw std::runtime_error("WheelBuilder: cannot write " + path.string());
    }
    ofs.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    if (!ofs) {
        throw std::runtime_error("WheelBuilder: write failed for " + path.string());
    }
    return path;
}

std::filesystem::path WheelBuilder::write_to_dir(const std::filesystem::path& dir) const {
    return write_to(dir / wheel_filename());
}

} // namespace yv::test_util
