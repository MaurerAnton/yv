#include "yv/wheel_builder.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include <zlib.h>

namespace yv::test_util {

namespace {

/// Записать поле длины len с нулевым завершением (формат POSIX ustar).
void write_octal(char* dst, std::size_t len, std::uint64_t value) {
    // Формируем восьмеричное представление в поле len-1 символов + '\0'.
    std::snprintf(dst, len, "%0*llo", static_cast<int>(len - 1),
                  static_cast<unsigned long long>(value));
    dst[len - 1] = '\0';
}

/// Сформировать 512-байтовый заголовок POSIX ustar для файла.
void build_ustar_header(const std::string& archive_path, std::size_t file_size,
                        std::uint8_t out[512]) {
    std::memset(out, 0, 512);

    std::string name = archive_path;
    std::string prefix;
    if (name.size() > 100) {
        // Ищем разделитель '/', чтобы разбить путь на prefix (<=155) и name (<=100).
        bool split_ok = false;
        for (std::size_t pos = name.rfind('/'); pos != std::string::npos && pos > 0;
             pos = name.rfind('/', pos - 1)) {
            const std::size_t prefix_len = pos;
            const std::size_t base_len = name.size() - pos - 1;
            if (prefix_len <= 155 && base_len <= 100 && base_len > 0) {
                prefix = name.substr(0, pos);
                name = name.substr(pos + 1);
                split_ok = true;
                break;
            }
        }
        if (!split_ok) {
            throw std::runtime_error("SdistBuilder: path too long for POSIX ustar: " +
                                     archive_path);
        }
    }

    std::memcpy(out + 0, name.data(), name.size());
    write_octal(reinterpret_cast<char*>(out + 100), 8, 0644);   // mode
    write_octal(reinterpret_cast<char*>(out + 108), 8, 0);      // uid
    write_octal(reinterpret_cast<char*>(out + 116), 8, 0);      // gid
    write_octal(reinterpret_cast<char*>(out + 124), 12, file_size); // size
    write_octal(reinterpret_cast<char*>(out + 136), 12, 0);     // mtime (детерминированный 0)
    std::memset(out + 148, ' ', 8);                             // chksum (пробелы при подсчёте)
    out[156] = '0';                                             // typeflag: обычный файл
    // linkname[100] = нули
    std::memcpy(out + 257, "ustar", 5);                         // magic ("ustar\0")
    out[262] = '\0';
    std::memcpy(out + 263, "00", 2);                            // version
    std::memcpy(out + 265, "root", 4);                          // uname
    std::memcpy(out + 297, "root", 4);                          // gname
    write_octal(reinterpret_cast<char*>(out + 329), 8, 0);      // devmajor
    write_octal(reinterpret_cast<char*>(out + 337), 8, 0);      // devminor
    if (!prefix.empty()) {
        std::memcpy(out + 345, prefix.data(), prefix.size());
    }

    // Вычисляем восьмеричную контрольную сумму заголовка.
    unsigned int sum = 0;
    for (int i = 0; i < 512; ++i) {
        sum += out[i];
    }
    std::snprintf(reinterpret_cast<char*>(out + 148), 7, "%06o", sum);
    out[154] = '\0';
    out[155] = ' ';
}

/// Сжать поток байт в формат gzip (RFC 1952) через zlib.
std::vector<std::uint8_t> gzip_compress(const std::vector<std::uint8_t>& input) {
    z_stream zs{};
    // 15 бит окна + 16 включает обёртку gzip.
    if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8,
                     Z_DEFAULT_STRATEGY) != Z_OK) {
        throw std::runtime_error("SdistBuilder: deflateInit2 failed");
    }

    zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(input.data()));
    zs.avail_in = static_cast<uInt>(input.size());

    std::vector<std::uint8_t> output;
    std::uint8_t chunk[16384];

    int ret = Z_OK;
    do {
        zs.next_out = chunk;
        zs.avail_out = sizeof(chunk);
        ret = deflate(&zs, Z_FINISH);
        if (ret == Z_STREAM_ERROR) {
            deflateEnd(&zs);
            throw std::runtime_error("SdistBuilder: deflate failed");
        }
        const std::size_t produced = sizeof(chunk) - zs.avail_out;
        output.insert(output.end(), chunk, chunk + produced);
    } while (ret != Z_STREAM_END);

    deflateEnd(&zs);
    return output;
}

/// Собрать пользовательский pyproject.toml для SdistBuilder.
std::string default_pyproject(const std::string& name, const std::string& version,
                              const std::string& requires_python,
                              const std::vector<std::string>& requires_dist) {
    std::ostringstream toml;
    toml << "[project]\n";
    toml << "name = \"" << name << "\"\n";
    toml << "version = \"" << version << "\"\n";
    if (!requires_python.empty()) {
        toml << "requires-python = \"" << requires_python << "\"\n";
    }
    toml << "dependencies = [\n";
    for (const auto& req : requires_dist) {
        toml << "    \"" << req << "\",\n";
    }
    toml << "]\n";
    toml << "\n[build-system]\n";
    toml << "requires = [\"setuptools>=61\"]\n";
    toml << "build-backend = \"setuptools.build_meta\"\n";
    return toml.str();
}

} // namespace

// ============================================================
// SdistBuilder
// ============================================================

SdistBuilder::SdistBuilder(std::string name, std::string version)
    : name_(std::move(name)), version_(std::move(version)) {}

SdistBuilder& SdistBuilder::set_name(std::string name) {
    name_ = std::move(name);
    return *this;
}

SdistBuilder& SdistBuilder::set_version(std::string version) {
    version_ = std::move(version);
    return *this;
}

SdistBuilder& SdistBuilder::set_summary(std::string summary) {
    summary_ = std::move(summary);
    return *this;
}

SdistBuilder& SdistBuilder::set_requires_python(std::string spec) {
    requires_python_ = std::move(spec);
    return *this;
}

SdistBuilder& SdistBuilder::add_requires_dist(std::string requirement) {
    requires_dist_.push_back(std::move(requirement));
    return *this;
}

SdistBuilder& SdistBuilder::set_pyproject_toml(std::string content) {
    custom_pyproject_ = std::move(content);
    return *this;
}

SdistBuilder& SdistBuilder::add_file(const std::string& rel_path, std::string_view content) {
    files_[rel_path] = std::string(content);
    return *this;
}

SdistBuilder& SdistBuilder::add_package(const std::string& pkg_name, std::string_view init_code) {
    files_[pkg_name + "/__init__.py"] = std::string(init_code);
    return *this;
}

SdistBuilder& SdistBuilder::add_module(const std::string& module_name, std::string_view code) {
    // Не дублируем суффикс `.py`, если имя уже оканчивается на `.py`.
    std::string filename = module_name.ends_with(".py") ? module_name : (module_name + ".py");
    files_[filename] = std::string(code);
    return *this;
}

std::string SdistBuilder::normalized_name() const {
    return normalize_wheel_name(name_);
}

std::string SdistBuilder::pkg_dir() const {
    return normalized_name() + "-" + version_;
}

std::string SdistBuilder::sdist_filename() const {
    return pkg_dir() + ".tar.gz";
}

std::string SdistBuilder::build_pkg_info() const {
    std::ostringstream out;
    out << "Metadata-Version: 2.3\n";
    out << "Name: " << name_ << "\n";
    out << "Version: " << version_ << "\n";
    if (!summary_.empty()) {
        out << "Summary: " << summary_ << "\n";
    }
    if (!requires_python_.empty()) {
        out << "Requires-Python: " << requires_python_ << "\n";
    }
    for (const auto& req : requires_dist_) {
        out << "Requires-Dist: " << req << "\n";
    }
    out << "\n";
    return out.str();
}

std::string SdistBuilder::build_pyproject() const {
    if (!custom_pyproject_.empty()) {
        return custom_pyproject_;
    }
    if (const auto it = files_.find("pyproject.toml"); it != files_.end()) {
        return it->second;
    }
    return default_pyproject(name_, version_, requires_python_, requires_dist_);
}

std::map<std::string, std::string> SdistBuilder::collect_files() const {
    const std::string base = pkg_dir();
    std::map<std::string, std::string> archive;
    archive[base + "/PKG-INFO"] = build_pkg_info();
    archive[base + "/pyproject.toml"] = build_pyproject();
    for (const auto& [rel, content] : files_) {
        if (rel == "pyproject.toml" && !custom_pyproject_.empty()) {
            continue;
        }
        archive[base + "/" + rel] = content;
    }
    return archive;
}

std::vector<std::string> SdistBuilder::file_list() const {
    const auto archive = collect_files();
    std::vector<std::string> paths;
    paths.reserve(archive.size());
    for (const auto& [path, _] : archive) {
        paths.push_back(path);
    }
    return paths;
}

std::vector<std::uint8_t> SdistBuilder::build_tar() const {
    const auto archive = collect_files();
    std::vector<std::uint8_t> tar;
    tar.reserve(1024 + archive.size() * 1024);

    for (const auto& [path, content] : archive) {
        std::uint8_t header[512];
        build_ustar_header(path, content.size(), header);
        tar.insert(tar.end(), header, header + 512);

        if (!content.empty()) {
            tar.insert(tar.end(), content.begin(), content.end());
            const std::size_t rem = content.size() % 512;
            if (rem != 0) {
                tar.insert(tar.end(), 512 - rem, 0);
            }
        }
    }

    // Два 512-байтовых нулевых блока завершают POSIX tar-архив.
    tar.insert(tar.end(), 1024, 0);
    return tar;
}

std::vector<std::uint8_t> SdistBuilder::build() const {
    const auto tar_bytes = build_tar();
    return gzip_compress(tar_bytes);
}

std::filesystem::path SdistBuilder::write_to(const std::filesystem::path& path) const {
    if (!path.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const auto bytes = build();
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        throw std::runtime_error("SdistBuilder: cannot write " + path.string());
    }
    ofs.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    if (!ofs) {
        throw std::runtime_error("SdistBuilder: write failed for " + path.string());
    }
    return path;
}

std::filesystem::path SdistBuilder::write_to_dir(const std::filesystem::path& dir) const {
    return write_to(dir / sdist_filename());
}

} // namespace yv::test_util
