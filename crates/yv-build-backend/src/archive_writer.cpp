// yv-build-backend: чистые C++ детерминированные ZIP и POSIX ustar TAR.GZ писатели

#include "yv/build_backend/archive_writer.hpp"
#include "yv/build_backend/settings.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>

namespace yv::build_backend {

namespace {

void append_u16_le(std::vector<std::uint8_t>& buf, std::uint16_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
}

void append_u32_le(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFF));
}

void dos_time_date(std::int64_t epoch, std::uint16_t& dos_time, std::uint16_t& dos_date) {
    std::time_t t = static_cast<std::time_t>(epoch);
    std::tm tm_utc{};
#if defined(_WIN32)
    gmtime_s(&tm_utc, &t);
#else
    gmtime_r(&t, &tm_utc);
#endif
    int year = tm_utc.tm_year + 1900;
    if (year < 1980) year = 1980;
    dos_time = static_cast<std::uint16_t>((tm_utc.tm_hour << 11) |
                                          (tm_utc.tm_min << 5) |
                                          (tm_utc.tm_sec >> 1));
    dos_date = static_cast<std::uint16_t>(((year - 1980) << 9) |
                                          ((tm_utc.tm_mon + 1) << 5) |
                                          tm_utc.tm_mday);
}

std::string normalize_archive_path(std::string path) {
    for (char& c : path) {
        if (c == '\\') c = '/';
    }
    while (!path.empty() && path.front() == '/') {
        path.erase(path.begin());
    }
    return path;
}

void write_octal(char* dst, std::size_t width, std::uint64_t value) {
    std::size_t digits = width - 1;
    dst[digits] = '\0';
    for (std::size_t i = digits; i > 0; --i) {
        dst[i - 1] = static_cast<char>('0' + (value & 7));
        value >>= 3;
    }
}

std::string read_entire_file(const std::filesystem::path& disk_path) {
    std::ifstream ifs(disk_path, std::ios::binary);
    if (!ifs) {
        throw BuildBackendError(BuildBackendError::Kind::MissingFile,
                                "Failed to read source file `" + disk_path.string() + "`");
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

} // namespace

// ============================================================================
// ZipDeterministicWriter
// ============================================================================

ZipDeterministicWriter::ZipDeterministicWriter(std::int64_t mtime_epoch)
    : mtime_epoch_(mtime_epoch) {}

void ZipDeterministicWriter::add_entry(std::string path_in_archive,
                                       const void* data,
                                       std::size_t size,
                                       bool executable,
                                       bool is_dir) {
    std::string name = normalize_archive_path(std::move(path_in_archive));
    if (is_dir && !name.empty() && name.back() != '/') {
        name.push_back('/');
    }

    const std::uint32_t crc = crc32_bytes(data, size);
    std::uint32_t comp_size = static_cast<std::uint32_t>(size);
    std::uint16_t method = 0; // STORED
    std::vector<std::uint8_t> compressed;

    if (!is_dir && size > 0) {
        compressed = deflate_raw(data, size, 6);
        if (compressed.size() < size) {
            method = 8; // DEFLATED
            comp_size = static_cast<std::uint32_t>(compressed.size());
        } else {
            compressed.clear();
        }
    }

    std::uint16_t dt = 0, dd = 0;
    dos_time_date(mtime_epoch_, dt, dd);

    std::uint32_t mode = is_dir ? 040755u : (executable ? 0100755u : 0100644u);
    std::uint32_t external_attrs = (mode << 16) | (is_dir ? 0x10u : 0u);

    // Локальный заголовок (30 байт)
    std::vector<std::uint8_t> local_hdr;
    local_hdr.reserve(30 + name.size());
    append_u32_le(local_hdr, 0x04034B50u);
    append_u16_le(local_hdr, 20);
    append_u16_le(local_hdr, 0);
    append_u16_le(local_hdr, method);
    append_u16_le(local_hdr, dt);
    append_u16_le(local_hdr, dd);
    append_u32_le(local_hdr, crc);
    append_u32_le(local_hdr, comp_size);
    append_u32_le(local_hdr, static_cast<std::uint32_t>(size));
    append_u16_le(local_hdr, static_cast<std::uint16_t>(name.size()));
    append_u16_le(local_hdr, 0);
    local_hdr.insert(local_hdr.end(), name.begin(), name.end());

    body_.insert(body_.end(), local_hdr.begin(), local_hdr.end());
    if (comp_size > 0) {
        if (method == 8) {
            body_.insert(body_.end(), compressed.begin(), compressed.end());
        } else {
            const auto* ptr = static_cast<const std::uint8_t*>(data);
            body_.insert(body_.end(), ptr, ptr + comp_size);
        }
    }

    CentralEntry ce;
    ce.name = name;
    ce.crc32 = crc;
    ce.comp_size = comp_size;
    ce.uncomp_size = static_cast<std::uint32_t>(size);
    ce.local_header_offset = current_offset_;
    ce.method = method;
    ce.external_attrs = external_attrs;
    ce.is_dir = is_dir;
    entries_.push_back(std::move(ce));

    current_offset_ += static_cast<std::uint32_t>(local_hdr.size()) + comp_size;

    if (!is_dir) {
        records_.emplace_back(name, sha256_base64url_nopad(data, size),
                              static_cast<std::uint64_t>(size));
    }
}

void ZipDeterministicWriter::add_file_from_disk(const std::filesystem::path& disk_path,
                                                std::string path_in_archive,
                                                bool executable) {
    std::string content = read_entire_file(disk_path);
    add_entry(std::move(path_in_archive), content.data(), content.size(), executable, false);
}

void ZipDeterministicWriter::add_string(std::string path_in_archive,
                                        std::string_view content,
                                        bool executable) {
    add_entry(std::move(path_in_archive), content.data(), content.size(), executable, false);
}

void ZipDeterministicWriter::finish(const std::filesystem::path& output_path) {
    if (output_path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(output_path.parent_path(), ec);
    }
    std::ofstream out_(output_path, std::ios::binary | std::ios::trunc);
    if (!out_) {
        throw BuildBackendError(BuildBackendError::Kind::IoError,
                                "Failed to open output file `" + output_path.string() + "`");
    }
    if (!body_.empty()) {
        out_.write(reinterpret_cast<const char*>(body_.data()),
                   static_cast<std::streamsize>(body_.size()));
    }

    const std::uint32_t cd_offset = current_offset_;
    std::uint16_t dt = 0, dd = 0;
    dos_time_date(mtime_epoch_, dt, dd);

    // Central directory entries
    std::vector<std::uint8_t> cd;
    for (const auto& e : entries_) {
        append_u32_le(cd, 0x02014B50u);
        append_u16_le(cd, 0x031E); // Unix + 3.0
        append_u16_le(cd, 20);
        append_u16_le(cd, 0);
        append_u16_le(cd, e.method);
        append_u16_le(cd, dt);
        append_u16_le(cd, dd);
        append_u32_le(cd, e.crc32);
        append_u32_le(cd, e.comp_size);
        append_u32_le(cd, e.uncomp_size);
        append_u16_le(cd, static_cast<std::uint16_t>(e.name.size()));
        append_u16_le(cd, 0);
        append_u16_le(cd, 0);
        append_u16_le(cd, 0);
        append_u16_le(cd, 0);
        append_u32_le(cd, e.external_attrs);
        append_u32_le(cd, e.local_header_offset);
        cd.insert(cd.end(), e.name.begin(), e.name.end());
    }
    out_.write(reinterpret_cast<const char*>(cd.data()),
               static_cast<std::streamsize>(cd.size()));

    // End of central directory record (22 байта)
    const std::uint32_t cd_size = static_cast<std::uint32_t>(cd.size());
    const std::uint16_t count = static_cast<std::uint16_t>(entries_.size());
    std::vector<std::uint8_t> eocd;
    eocd.reserve(22);
    append_u32_le(eocd, 0x06054B50u);
    append_u16_le(eocd, 0);
    append_u16_le(eocd, 0);
    append_u16_le(eocd, count);
    append_u16_le(eocd, count);
    append_u32_le(eocd, cd_size);
    append_u32_le(eocd, cd_offset);
    append_u16_le(eocd, 0);

    out_.write(reinterpret_cast<const char*>(eocd.data()),
               static_cast<std::streamsize>(eocd.size()));
    out_.flush();
    if (!out_) {
        throw BuildBackendError(BuildBackendError::Kind::IoError,
                                "Failed to write ZIP archive `" + output_path.string() + "`");
    }
}

// ============================================================================
// TarGzDeterministicWriter
// ============================================================================

TarGzDeterministicWriter::TarGzDeterministicWriter(std::int64_t mtime_epoch)
    : mtime_epoch_(mtime_epoch) {}

void TarGzDeterministicWriter::add_file(std::string path_in_archive,
                                        const void* data,
                                        std::size_t size,
                                        bool executable) {
    std::string name = normalize_archive_path(std::move(path_in_archive));
    if (name.size() > 100) {
        throw BuildBackendError(BuildBackendError::Kind::TarError,
                                "POSIX ustar path exceeds 100 bytes: `" + name + "`");
    }

    std::array<char, 512> hdr{};
    std::memcpy(hdr.data(), name.data(), name.size());
    write_octal(hdr.data() + 100, 8, executable ? 0755u : 0644u);
    write_octal(hdr.data() + 108, 8, 0); // uid
    write_octal(hdr.data() + 116, 8, 0); // gid
    write_octal(hdr.data() + 124, 12, static_cast<std::uint64_t>(size));
    write_octal(hdr.data() + 136, 12, static_cast<std::uint64_t>(mtime_epoch_));
    std::memset(hdr.data() + 148, ' ', 8);
    hdr[156] = '0'; // обычный файл
    std::memcpy(hdr.data() + 257, "ustar", 5);
    hdr[263] = '0';
    hdr[264] = '0';

    unsigned int sum = 0;
    for (unsigned char c : hdr) {
        sum += c;
    }
    std::snprintf(hdr.data() + 148, 8, "%06o", sum & 0777777u);
    hdr[154] = '\0';
    hdr[155] = ' ';

    tar_buffer_.insert(tar_buffer_.end(), hdr.begin(), hdr.end());

    const auto* ptr = static_cast<const std::uint8_t*>(data);
    tar_buffer_.insert(tar_buffer_.end(), ptr, ptr + size);
    std::size_t rem = size % 512;
    if (rem != 0) {
        tar_buffer_.insert(tar_buffer_.end(), 512 - rem, 0);
    }
}

void TarGzDeterministicWriter::add_file_from_disk(const std::filesystem::path& disk_path,
                                                  std::string path_in_archive,
                                                  bool executable) {
    std::string content = read_entire_file(disk_path);
    add_file(std::move(path_in_archive), content.data(), content.size(), executable);
}

void TarGzDeterministicWriter::add_string(std::string path_in_archive,
                                          std::string_view content,
                                          bool executable) {
    add_file(std::move(path_in_archive), content.data(), content.size(), executable);
}

void TarGzDeterministicWriter::finish(const std::filesystem::path& output_path) {
    if (output_path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(output_path.parent_path(), ec);
    }
    // Два 512-байтных нулевых блока обозначают конец архива POSIX ustar
    tar_buffer_.insert(tar_buffer_.end(), 1024, 0);

    std::vector<std::uint8_t> gz = gzip_compress(tar_buffer_.data(), tar_buffer_.size(), 6);
    if (gz.size() >= 10) {
        std::uint32_t mt = static_cast<std::uint32_t>(mtime_epoch_);
        gz[4] = static_cast<std::uint8_t>(mt & 0xFF);
        gz[5] = static_cast<std::uint8_t>((mt >> 8) & 0xFF);
        gz[6] = static_cast<std::uint8_t>((mt >> 16) & 0xFF);
        gz[7] = static_cast<std::uint8_t>((mt >> 24) & 0xFF);
        gz[9] = 3; // Unix
    }

    std::ofstream ofs(output_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        throw BuildBackendError(BuildBackendError::Kind::IoError,
                                "Failed to open output file `" + output_path.string() + "`");
    }
    ofs.write(reinterpret_cast<const char*>(gz.data()), static_cast<std::streamsize>(gz.size()));
    ofs.flush();
    if (!ofs) {
        throw BuildBackendError(BuildBackendError::Kind::IoError,
                                "Failed to write TAR.GZ archive `" + output_path.string() + "`");
    }
}

} // namespace yv::build_backend
