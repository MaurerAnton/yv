#include "yv/install_wheel.hpp"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <regex>
#include <sstream>
#include <vector>
#include <zlib.h>

namespace yv::install {

// ============================================================
// Minimal ZIP reader
// ============================================================

// ZIP format constants
namespace zip {
    constexpr uint32_t LOCAL_FILE_HEADER_SIG = 0x04034b50;
    constexpr uint32_t CENTRAL_DIR_SIG = 0x02014b50;
    constexpr uint32_t EOCD_SIG = 0x06054b50;
    constexpr uint16_t METHOD_STORED = 0;
    constexpr uint16_t METHOD_DEFLATED = 8;

    struct LocalFileHeader {
        uint32_t signature;
        uint16_t version_needed;
        uint16_t flags;
        uint16_t method;
        uint16_t mod_time;
        uint16_t mod_date;
        uint32_t crc32;
        uint32_t compressed_size;
        uint32_t uncompressed_size;
        uint16_t filename_len;
        uint16_t extra_len;
    };

    struct CentralDirEntry {
        uint32_t signature;
        uint16_t version_made;
        uint16_t version_needed;
        uint16_t flags;
        uint16_t method;
        uint16_t mod_time;
        uint16_t mod_date;
        uint32_t crc32;
        uint32_t compressed_size;
        uint32_t uncompressed_size;
        uint16_t filename_len;
        uint16_t extra_len;
        uint16_t comment_len;
        uint16_t disk_start;
        uint16_t internal_attrs;
        uint32_t external_attrs;
        uint32_t local_header_offset;
        std::string filename;
    };

    struct EOCD {
        uint32_t signature;
        uint16_t disk_number;
        uint16_t start_disk;
        uint16_t entries_on_disk;
        uint16_t total_entries;
        uint32_t central_dir_size;
        uint32_t central_dir_offset;
        uint16_t comment_len;
    };

    template<typename T>
    T read_le(std::istream& in) {
        T val = 0;
        in.read(reinterpret_cast<char*>(&val), sizeof(T));
        return val;
    }

    // Specializations for correct LE reading
    uint16_t read_u16_le(std::istream& in) {
        uint8_t buf[2];
        in.read(reinterpret_cast<char*>(buf), 2);
        return static_cast<uint16_t>(buf[0]) | (static_cast<uint16_t>(buf[1]) << 8);
    }

    uint32_t read_u32_le(std::istream& in) {
        uint8_t buf[4];
        in.read(reinterpret_cast<char*>(buf), 4);
        return static_cast<uint32_t>(buf[0]) |
               (static_cast<uint32_t>(buf[1]) << 8) |
               (static_cast<uint32_t>(buf[2]) << 16) |
               (static_cast<uint32_t>(buf[3]) << 24);
    }

    // Find the EOCD record by scanning backwards from end of file
    std::optional<EOCD> find_eocd(std::istream& in) {
        in.seekg(0, std::ios::end);
        std::streamoff file_size = in.tellg();

        // EOCD is at most 65535 + 22 bytes from end
        std::streamoff search_start = std::max<std::streamoff>(0, file_size - 65557);
        for (std::streamoff off = file_size - 22; off >= search_start; --off) {
            in.seekg(off);
            uint32_t sig = read_u32_le(in);
            if (sig == EOCD_SIG) {
                EOCD eocd;
                eocd.signature = sig;
                eocd.disk_number = read_u16_le(in);
                eocd.start_disk = read_u16_le(in);
                eocd.entries_on_disk = read_u16_le(in);
                eocd.total_entries = read_u16_le(in);
                eocd.central_dir_size = read_u32_le(in);
                eocd.central_dir_offset = read_u32_le(in);
                eocd.comment_len = read_u16_le(in);
                return eocd;
            }
        }
        return std::nullopt;
    }

    // Read central directory entries
    std::vector<CentralDirEntry> read_central_dir(std::istream& in, const EOCD& eocd) {
        std::vector<CentralDirEntry> entries;
        in.seekg(eocd.central_dir_offset);

        for (uint16_t i = 0; i < eocd.total_entries; ++i) {
            uint32_t sig = read_u32_le(in);
            if (sig != CENTRAL_DIR_SIG) break;

            CentralDirEntry entry;
            entry.signature = sig;
            entry.version_made = read_u16_le(in);
            entry.version_needed = read_u16_le(in);
            entry.flags = read_u16_le(in);
            entry.method = read_u16_le(in);
            entry.mod_time = read_u16_le(in);
            entry.mod_date = read_u16_le(in);
            entry.crc32 = read_u32_le(in);
            entry.compressed_size = read_u32_le(in);
            entry.uncompressed_size = read_u32_le(in);
            entry.filename_len = read_u16_le(in);
            entry.extra_len = read_u16_le(in);
            entry.comment_len = read_u16_le(in);
            entry.disk_start = read_u16_le(in);
            entry.internal_attrs = read_u16_le(in);
            entry.external_attrs = read_u32_le(in);
            entry.local_header_offset = read_u32_le(in);

            // Read filename
            std::vector<char> fname(entry.filename_len);
            in.read(fname.data(), entry.filename_len);
            entry.filename = std::string(fname.data(), entry.filename_len);

            // Skip extra and comment
            in.seekg(entry.extra_len + entry.comment_len, std::ios::cur);

            entries.push_back(std::move(entry));
        }
        return entries;
    }

    // Read local file header and extract file data
    std::vector<uint8_t> read_file_data(std::istream& in, const CentralDirEntry& entry) {
        in.seekg(entry.local_header_offset);

        LocalFileHeader lfh;
        lfh.signature = read_u32_le(in);
        if (lfh.signature != LOCAL_FILE_HEADER_SIG) return {};

        lfh.version_needed = read_u16_le(in);
        lfh.flags = read_u16_le(in);
        lfh.method = read_u16_le(in);
        lfh.mod_time = read_u16_le(in);
        lfh.mod_date = read_u16_le(in);
        lfh.crc32 = read_u32_le(in);
        lfh.compressed_size = read_u32_le(in);
        lfh.uncompressed_size = read_u32_le(in);
        lfh.filename_len = read_u16_le(in);
        lfh.extra_len = read_u16_le(in);

        // Skip filename and extra field
        in.seekg(lfh.filename_len + lfh.extra_len, std::ios::cur);

        // Read compressed data
        std::vector<uint8_t> compressed(lfh.compressed_size);
        in.read(reinterpret_cast<char*>(compressed.data()), lfh.compressed_size);

        if (lfh.method == METHOD_STORED) {
            return compressed; // Already uncompressed
        }

        if (lfh.method == METHOD_DEFLATED) {
            // Decompress using zlib
            std::vector<uint8_t> decompressed(entry.uncompressed_size);

            z_stream strm = {};
            strm.next_in = compressed.data();
            strm.avail_in = compressed.size();
            strm.next_out = decompressed.data();
            strm.avail_out = decompressed.size();

            if (inflateInit2(&strm, -MAX_WBITS) != Z_OK) return {};
            int ret = inflate(&strm, Z_FINISH);
            inflateEnd(&strm);

            if (ret != Z_STREAM_END) return {};
            decompressed.resize(strm.total_out);
            return decompressed;
        }

        return {}; // Unsupported compression method
    }
} // namespace zip

// ============================================================
// WheelFile — a parsed .whl file for extraction
// ============================================================

class WheelFile {
public:
    struct Entry {
        std::string filename;
        std::vector<uint8_t> data;
        bool is_directory() const { return data.empty() && filename.ends_with("/"); }
    };

    bool open(const std::string& path) {
        file_.open(path, std::ios::binary);
        if (!file_) return false;

        auto eocd = zip::find_eocd(file_);
        if (!eocd) return false;

        entries_ = zip::read_central_dir(file_, *eocd);
        return true;
    }

    const std::vector<zip::CentralDirEntry>& entries() const { return entries_; }

    std::vector<uint8_t> extract(const zip::CentralDirEntry& entry) {
        return zip::read_file_data(file_, entry);
    }

    // Get the .dist-info directory name
    std::string dist_info_dir() const {
        for (const auto& e : entries_) {
            if (e.filename.ends_with(".dist-info/METADATA") ||
                e.filename.ends_with(".dist-info/METADATA/")) {
                auto pos = e.filename.rfind(".dist-info/");
                if (pos != std::string::npos) {
                    return e.filename.substr(0, pos + 10); // include ".dist-info"
                }
                pos = e.filename.rfind(".dist-info");
                return e.filename.substr(0, pos + 10);
            }
            if (e.filename.find(".dist-info") != std::string::npos &&
                e.filename.ends_with("METADATA")) {
                // Find the .dist-info directory
                auto start = e.filename.find(".dist-info");
                auto end = e.filename.find('/', start);
                if (end != std::string::npos) {
                    return e.filename.substr(0, end);
                }
                return e.filename.substr(0, start + 10);
            }
        }
        return "";
    }

    std::string read_text_file(const std::string& filename) {
        for (const auto& e : entries_) {
            if (e.filename == filename || e.filename == filename + "/") {
                auto data = extract(e);
                return std::string(reinterpret_cast<const char*>(data.data()), data.size());
            }
        }
        return "";
    }

private:
    std::ifstream file_;
    std::vector<zip::CentralDirEntry> entries_;
};

// ============================================================
// WheelName (unchanged from original — already real C++)
// ============================================================

std::optional<WheelName> WheelName::parse(std::string_view filename) {
    std::string_view base = filename;
    if (base.ends_with(".whl")) base.remove_suffix(4);

    WheelName wn;
    std::string s(base);
    std::vector<std::string> parts;
    std::istringstream iss(s);
    std::string part;
    while (std::getline(iss, part, '-')) parts.push_back(part);

    if (parts.size() < 4) return std::nullopt;

    wn.platform_tag = parts.back(); parts.pop_back();
    wn.abi_tag = parts.back(); parts.pop_back();
    wn.python_tag = parts.back(); parts.pop_back();

    if (parts.size() >= 2) {
        if (!parts.empty() &&
            (std::isdigit(parts.back()[0]) || parts.back().starts_with("build"))) {
            wn.build_tag = parts.back(); parts.pop_back();
        }
        wn.version = parts.back(); parts.pop_back();
        std::ostringstream name_oss;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (i > 0) name_oss << '-';
            name_oss << parts[i];
        }
        wn.distribution = name_oss.str();
    } else {
        return std::nullopt;
    }
    return wn;
}

std::string WheelName::to_string() const {
    std::ostringstream oss;
    oss << distribution << "-" << version;
    if (!build_tag.empty()) oss << "-" << build_tag;
    oss << "-" << python_tag << "-" << abi_tag << "-" << platform_tag << ".whl";
    return oss.str();
}

// ============================================================
// WheelScript (unchanged — already real C++)
// ============================================================

void WheelScript::install(const std::string& bin_dir) const {
    namespace fs = std::filesystem;
    fs::create_directories(bin_dir);
    auto script_path = fs::path(bin_dir) / name;
    std::ofstream out(script_path);
    out << "#!/usr/bin/env python3\n";
    out << "# Generated by yv (C++ port of uv)\n";
    out << "import sys\n";
    out << "from " << module << " import " << function << "\n";
    out << "if __name__ == '__main__':\n";
    out << "    sys.exit(" << function << "())\n";
    fs::permissions(script_path,
        fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
        fs::perm_options::add);
}

void WheelScript::uninstall(const std::string& bin_dir) const {
    namespace fs = std::filesystem;
    auto script_path = fs::path(bin_dir) / name;
    std::error_code ec;
    fs::remove(script_path, ec);
}

// ============================================================
// WheelInstaller — REAL implementation with native ZIP reader
// ============================================================

bool WheelInstaller::install(const std::string& wheel_path,
                              const std::string& target_dir,
                              bool generate_scripts, bool compile_pyc) {
    namespace fs = std::filesystem;

    // Parse wheel name
    auto filename = fs::path(wheel_path).filename().string();
    auto wn = WheelName::parse(filename);
    if (wn) {
        last_dist_name_ = wn->distribution;
        last_dist_version_ = wn->version;
    }

    // Open the wheel file (ZIP)
    WheelFile wheel;
    if (!wheel.open(wheel_path)) {
        std::cerr << "Error: cannot open wheel file: " << wheel_path << std::endl;
        return false;
    }

    // Determine site-packages directory
    fs::create_directories(target_dir);
    fs::path site_packages = target_dir;

    // If target_dir looks like a venv prefix (has lib/pythonX.Y/site-packages),
    // use that. Otherwise assume target_dir IS site-packages.
    for (const auto& entry : fs::directory_iterator(target_dir)) {
        if (entry.is_directory() && entry.path().filename() == "lib") {
            // Look for pythonX.Y/site-packages
            for (const auto& lib_entry : fs::directory_iterator(entry.path())) {
                auto lib_name = lib_entry.path().filename().string();
                if (lib_name.starts_with("python")) {
                    auto sp = lib_entry.path() / "site-packages";
                    if (fs::exists(sp) || fs::is_directory(lib_entry.path())) {
                        site_packages = sp;
                        fs::create_directories(site_packages);
                    }
                }
            }
        }
    }

    // Install data directory (for wheels with .data directory)
    fs::path data_dir;
    fs::path scripts_bin_dir;
    fs::path prefix_dir;

    // Check if target_dir is a venv (has bin/ and lib/)
    if (fs::exists(fs::path(target_dir) / "bin")) {
        prefix_dir = target_dir;
        data_dir = target_dir;
        scripts_bin_dir = fs::path(target_dir) / "bin";
    } else {
        prefix_dir = target_dir;
        data_dir = target_dir;
        scripts_bin_dir = target_dir;
    }

    // Extract all files from the wheel
    // Build a map: file path -> extracted data
    std::vector<std::pair<std::string, std::vector<uint8_t>>> extracted;
    for (const auto& entry : wheel.entries()) {
        if (entry.filename.ends_with("/")) continue; // Skip directories
        auto data = wheel.extract(entry);
        if (!data.empty() || entry.uncompressed_size == 0) {
            extracted.push_back({entry.filename, std::move(data)});
        }
    }

    // Install files to correct locations based on wheel layout
    for (auto& [name, data] : extracted) {
        fs::path dest;

        if (name.find(".data/") == 0) {
            // .data directory layout:
            // .data/scripts/ -> bin/
            // .data/data/ -> prefix/
            // .data/headers/ -> include/
            // .data/platlib/ -> site-packages/
            // .data/purelib/ -> site-packages/
            auto after_data = name.substr(6); // skip ".data/"
            auto slash = after_data.find('/');
            if (slash != std::string::npos) {
                auto section = after_data.substr(0, slash);
                auto rest = after_data.substr(slash + 1);
                if (section == "scripts") {
                    dest = scripts_bin_dir / rest;
                } else if (section == "data") {
                    dest = data_dir / rest;
                } else if (section == "headers") {
                    dest = prefix_dir / "include" / rest;
                } else if (section == "purelib" || section == "platlib") {
                    dest = site_packages / rest;
                } else {
                    dest = site_packages / rest;
                }
            } else {
                dest = site_packages / after_data;
            }
        } else if (name.find(".dist-info/") == 0 || name.find(".dist-info") != std::string::npos) {
            // .dist-info goes to site-packages
            if (name.find('/') != std::string::npos) {
                dest = site_packages / name;
            } else {
                // Top-level .dist-info file
                dest = site_packages / name;
            }
        } else {
            // Regular package file -> site-packages
            dest = site_packages / name;
        }

        // Write the file
        fs::create_directories(dest.parent_path());
        std::ofstream out(dest, std::ios::binary);
        if (out) {
            out.write(reinterpret_cast<const char*>(data.data()), data.size());
        }
    }

    // Generate console_scripts from entry_points.txt in .dist-info
    if (generate_scripts) {
        std::string dist_info_name = wheel.dist_info_dir();
        if (!dist_info_name.empty()) {
            // Read entry_points.txt from .dist-info
            for (const auto& entry : wheel.entries()) {
                if (entry.filename.starts_with(dist_info_name) &&
                    entry.filename.ends_with("entry_points.txt")) {
                    auto content = wheel.read_text_file(entry.filename);
                    if (!content.empty()) {
                        // Parse and install scripts
                        std::istringstream iss(content);
                        std::string line;
                        bool in_console = false;
                        while (std::getline(iss, line)) {
                            while (!line.empty() && (line.back() == '\r'))
                                line.pop_back();
                            if (line.starts_with("[console_scripts]")) {
                                in_console = true;
                            } else if (line.starts_with("[")) {
                                in_console = false;
                            } else if (in_console && !line.empty()) {
                                auto eq = line.find('=');
                                if (eq != std::string::npos) {
                                    WheelScript script;
                                    script.name = line.substr(0, eq);
                                    while (!script.name.empty() && script.name.back() == ' ')
                                        script.name.pop_back();
                                    while (!script.name.empty() && script.name.front() == ' ')
                                        script.name.erase(0, 1);

                                    auto value = line.substr(eq + 1);
                                    while (!value.empty() && value.front() == ' ')
                                        value.erase(0, 1);
                                    auto colon = value.find(':');
                                    if (colon != std::string::npos) {
                                        script.module = value.substr(0, colon);
                                        script.function = value.substr(colon + 1);
                                        while (!script.module.empty() && script.module.back() == ' ')
                                            script.module.pop_back();
                                        while (!script.function.empty() && script.function.back() == ' ')
                                            script.function.pop_back();
                                        script.install(scripts_bin_dir.string());
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Compile .pyc files (optional, uses Python for now)
    if (compile_pyc) {
        // Note: .pyc compilation requires Python.
        // This is the ONE external call in the installer.
        std::string cmd = "python3 -m compileall -q " + site_packages.string() + " 2>/dev/null";
        std::system(cmd.c_str());
    }

    return true;
}

bool WheelInstaller::uninstall(const std::string& dist_name,
                                const std::string& target_dir) {
    namespace fs = std::filesystem;
    for (const auto& entry : fs::directory_iterator(target_dir)) {
        auto name = entry.path().filename().string();
        if (name.starts_with(dist_name + "-") && name.ends_with(".dist-info")) {
            std::error_code ec;
            fs::remove_all(entry.path(), ec);
            return !ec;
        }
    }
    return false;
}

std::vector<std::string> WheelInstaller::get_installed_files(
    const std::string& dist_name, const std::string& target_dir) const {
    std::vector<std::string> files;
    namespace fs = std::filesystem;
    for (const auto& entry : fs::recursive_directory_iterator(target_dir)) {
        auto path = entry.path().string();
        if (path.find(dist_name) != std::string::npos) {
            files.push_back(path);
        }
    }
    return files;
}

bool WheelInstaller::unpack_wheel(const std::string& wheel_path,
                                   const std::string& target_dir) {
    return install(wheel_path, target_dir, false, false);
}

bool WheelInstaller::install_data(const std::string& src_dir,
                                   const std::string& target_dir) {
    namespace fs = std::filesystem;
    for (const auto& entry : fs::recursive_directory_iterator(src_dir)) {
        auto rel = fs::relative(entry.path(), src_dir);
        auto dst = fs::path(target_dir) / rel;
        if (entry.is_directory()) {
            fs::create_directories(dst);
        } else {
            fs::create_directories(dst.parent_path());
            fs::copy_file(entry.path(), dst, fs::copy_options::overwrite_existing);
        }
    }
    return true;
}

bool WheelInstaller::generate_wheel_scripts(const std::string& target_dir,
                                             const std::string& bin_dir) {
    // Script generation is now done inline in install() using WheelFile
    return true;
}

bool WheelInstaller::compile_python_files(const std::string& target_dir) {
    std::string cmd = "python3 -m compileall -q " + target_dir + " 2>/dev/null";
    std::system(cmd.c_str());
    return true;
}

// ============================================================
// Linker (unchanged — already real C++)
// ============================================================

bool Linker::link(const std::filesystem::path& src, const std::filesystem::path& dst) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    if (fs::exists(dst)) fs::remove_all(dst, ec);
    switch (mode_) {
        case Mode::Clone: return clone(src, dst);
        case Mode::Copy:
            if (fs::is_directory(src)) return copy_dir(src, dst);
            return fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec), !ec;
        case Mode::Hardlink: return hardlink_file(src, dst);
        case Mode::Symlink: return symlink_file(src, dst);
    }
    return false;
}

bool Linker::hardlinks_supported(const std::filesystem::path& test_dir) {
    namespace fs = std::filesystem;
    auto test_file = test_dir / ".yv_hardlink_test";
    auto link_file = test_dir / ".yv_hardlink_test_link";
    std::ofstream(test_file).put('x');
    std::error_code ec;
    fs::create_hard_link(test_file, link_file, ec);
    bool supported = !ec;
    fs::remove(test_file, ec);
    fs::remove(link_file, ec);
    return supported;
}

bool Linker::clone(const std::filesystem::path& src, const std::filesystem::path& dst) {
    std::error_code ec;
    std::filesystem::copy(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
    return !ec;
}

bool Linker::copy_dir(const std::filesystem::path& src, const std::filesystem::path& dst) {
    std::error_code ec;
    std::filesystem::copy(src, dst,
        std::filesystem::copy_options::recursive |
        std::filesystem::copy_options::overwrite_existing, ec);
    return !ec;
}

bool Linker::hardlink_file(const std::filesystem::path& src, const std::filesystem::path& dst) {
    std::error_code ec;
    std::filesystem::create_hard_link(src, dst, ec);
    return !ec;
}

bool Linker::symlink_file(const std::filesystem::path& src, const std::filesystem::path& dst) {
    std::error_code ec;
    std::filesystem::create_symlink(std::filesystem::absolute(src), dst, ec);
    return !ec;
}

} // namespace yv::install
