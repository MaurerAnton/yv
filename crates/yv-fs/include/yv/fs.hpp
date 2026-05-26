#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <system_error>
#include <fstream>
#include <functional>
#include <chrono>
#include <thread>
#include <cstdio>

namespace fs = std::filesystem;

namespace yv::fs_util {

// ============================================================
// Simplified path display (like dunce::simplified)
// ============================================================

/// Strip \\\\?\\ prefix on Windows, noop elsewhere
inline fs::path simplified(const fs::path& p) {
#ifdef _WIN32
    std::string s = p.string();
    if (s.starts_with("\\\\?\\")) return fs::path(s.substr(4));
#endif
    return p;
}

inline std::string simplified_display(const fs::path& p) {
    return simplified(p).string();
}

/// Canonicalize without \\\\?\\ prefix on Windows
inline fs::path simple_canonicalize(const fs::path& p) {
    std::error_code ec;
    auto canon = fs::canonical(p, ec);
    if (ec) {
        // Fallback to absolute if canonicalize fails
        auto abs = fs::absolute(p);
        if (fs::exists(abs)) return abs;
        return p;
    }
    return simplified(canon);
}

/// User-facing path display (relative to CWD if possible)
inline std::string user_display(const fs::path& p) {
    auto s = simplified(p);
    std::error_code ec;
    auto cwd = fs::current_path(ec);
    if (!ec) {
        // Try to make relative
        auto rel = fs::relative(s, cwd, ec);
        if (!ec && !rel.empty() && rel.string().size() < s.string().size())
            return rel.string();
    }
    // If CWD is root, display absolute
    if (s.has_root_path() && s.root_path() == s) return s.string();
    return s.string();
}

// ============================================================
// Path normalization
// ============================================================

/// Normalize a path (remove ., .., //)
inline fs::path normalize_path(const fs::path& p) {
    fs::path result;
    for (const auto& part : p) {
        if (part == ".") continue;
        if (part == "..") {
            if (!result.empty() && result.filename() != "..")
                result = result.parent_path();
            else
                result /= part;
        } else {
            result /= part;
        }
    }
    return result;
}

/// Normalize an absolute path, error if .. escapes root
inline std::optional<fs::path> normalize_absolute_path(const fs::path& p) {
    fs::path result;
    for (const auto& part : p) {
        if (part == ".") continue;
        if (part == "..") {
            if (result.empty() || result == result.root_path())
                return std::nullopt;
            result = result.parent_path();
        } else {
            result /= part;
        }
    }
    return result;
}

/// Compute relative path from `path` to `base`
inline std::optional<fs::path> relative_to(const fs::path& path, const fs::path& base) {
    std::error_code ec;
    return fs::relative(path, base, ec);
}

// ============================================================
// File existence checks
// ============================================================

/// Check if two paths refer to the same file, allowing either to not exist
inline std::optional<bool> is_same_file_allow_missing(const fs::path& left, const fs::path& right) {
    if (left == right) return true;
    std::error_code ec;
    if (fs::equivalent(left, right, ec)) return true;
    if (ec) {
        // One might not exist - compare parents
        auto lp = left.parent_path();
        auto rp = right.parent_path();
        if (lp.empty() || rp.empty()) return std::nullopt;
        if (fs::equivalent(lp, rp, ec))
            return left.filename() == right.filename();
        return std::nullopt;
    }
    return false;
}

// ============================================================
// Symlink helpers
// ============================================================

/// Create a symlink at dst pointing to src, atomically replacing if needed
inline void replace_symlink(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::create_symlink(src, dst, ec);
    if (ec && ec == std::errc::file_exists) {
        // Replace via temp file
        auto parent = dst.parent_path();
        auto temp = parent / fs::path("link_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_symlink(src, temp, ec);
        if (!ec) {
            fs::rename(temp, dst, ec);
            if (ec) fs::remove(temp, ec);
        }
    }
}

/// Create symlink or copy on Windows (symlink_or_copy_file)
inline void symlink_or_copy_file(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
#ifdef _WIN32
    fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
#else
    fs::create_symlink(src, dst, ec);
#endif
}

/// Read symlink target
inline fs::path read_link(const fs::path& p) {
    std::error_code ec;
    return fs::read_symlink(p, ec);
}

// ============================================================
// Atomic writes
// ============================================================

/// Write data to path atomically via temp file + rename
inline void write_atomic(const fs::path& path, std::string_view data) {
    auto parent = path.parent_path();
    auto tmp = parent / fs::path(".tmp_" + path.filename().string() + "_" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    {
        std::ofstream f(tmp, std::ios::binary);
        f.write(data.data(), static_cast<std::streamsize>(data.size()));
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) fs::remove(tmp, ec);
}

/// Copy file atomically
inline void copy_atomic(const fs::path& from, const fs::path& to) {
    auto parent = to.parent_path();
    auto tmp = parent / fs::path(".tmp_" + to.filename().string() + "_" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    fs::copy_file(from, tmp, ec);
    if (!ec) {
        fs::rename(tmp, to, ec);
        if (ec) fs::remove(tmp, ec);
    }
}

// ============================================================
// Rename with retry (Windows antivirus mitigation)
// ============================================================

inline void rename_with_retry(const fs::path& from, const fs::path& to, int max_retries = 10) {
    for (int i = 0; i < max_retries; ++i) {
        std::error_code ec;
        fs::rename(from, to, ec);
        if (!ec) return;
        if (ec != std::errc::permission_denied) throw fs::filesystem_error("rename_with_retry", ec);
        // Backoff: 10ms, 20ms, 40ms, ..., ~5s
        std::this_thread::sleep_for(std::chrono::milliseconds(10 * (1 << i)));
    }
    // Last attempt
    fs::rename(from, to);
}

/// Generic retry wrapper for file operations
template <typename F>
inline auto with_retry(const fs::path& from, const fs::path& to, F&& op, int max_retries = 10) -> decltype(op()) {
    for (int i = 0; i < max_retries; ++i) {
        auto result = op();
        if (result) return result; // assume success if truthy
        if constexpr (requires { result.has_value(); }) {
            if (result) return result;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10 * (1 << i)));
    }
    return op();
}

// ============================================================
// Temp file in directory
// ============================================================

inline fs::path tempfile_in(const fs::path& dir) {
    auto tmp = dir / fs::path("tmp_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    // Ensure unique
    while (fs::exists(tmp))
        tmp = dir / fs::path("tmp_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    return tmp;
}

// ============================================================
// CACHEDIR.TAG
// ============================================================

constexpr const char CACHEDIR_TAG_HEADER[] = "Signature: 8a477f597d28d172789f06886806bc55";

inline void ensure_cache_dir_tag(const fs::path& dir) {
    auto tag = dir / "CACHEDIR.TAG";
    std::error_code ec;
    if (fs::exists(tag, ec)) return;
    std::ofstream f(tag, std::ios::binary);
    if (f) f.write(CACHEDIR_TAG_HEADER, sizeof(CACHEDIR_TAG_HEADER) - 1);
}

// ============================================================
// Executable check
// ============================================================

/// Check if a path points to a runnable executable
inline bool is_executable(const fs::path& p) {
    std::error_code ec;
    auto status = fs::status(p, ec);
    if (ec) return false;

    if (fs::is_regular_file(status) || fs::is_symlink(status)) {
#ifdef _WIN32
        auto ext = p.extension().string();
        for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return ext == ".exe" || ext == ".com" || ext == ".bat" || ext == ".cmd";
#else
        // Check execute permission
        auto perms = status.permissions();
        return (perms & (fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec)) != fs::perms::none;
#endif
    }
    return false;
}

// ============================================================
// URL path normalization (for file:// URLs)
// ============================================================

inline std::string normalize_url_path(std::string_view path) {
    // Simple percent-decoding for common characters
    std::string result;
    result.reserve(path.size());
    for (size_t i = 0; i < path.size(); ++i) {
        if (path[i] == '%' && i + 2 < path.size()) {
            auto hex = path.substr(i + 1, 2);
            int val = 0;
            try { val = std::stoi(std::string(hex), nullptr, 16); } catch (...) {}
            result.push_back(static_cast<char>(val));
            i += 2;
        } else {
            result.push_back(path[i]);
        }
    }
#ifdef _WIN32
    // Strip leading / and convert forward to back slashes
    if (!result.empty() && result[0] == '/')
        result = result.substr(1);
    for (auto& c : result) if (c == '/') c = '\\';
#endif
    return result;
}

// ============================================================
// Verbose path (for Windows long path support)
// ============================================================

inline std::string verbatim_path(const fs::path& p) {
#ifdef _WIN32
    auto s = p.string();
    if (s.starts_with("\\\\?\\")) return s;
    if (s.size() >= 2 && s[1] == ':')
        return "\\\\?\\" + s;
    if (s.starts_with("\\\\"))
        return "\\\\?\\UNC\\" + s.substr(2);
#endif
    return p.string();
}

// ============================================================
// Link mode (for directory linking)
// ============================================================

enum class LinkMode {
    Clone,
    Copy,
    Hardlink,
    Symlink,
};

// ============================================================
// Python path escaping
// ============================================================

inline std::string escape_for_python(const fs::path& p) {
    auto s = p.string();
    std::string result;
    for (char c : s) {
        if (c == '\\') result += "\\\\";
        else if (c == '"') result += "\\\"";
        else result.push_back(c);
    }
    return result;
}

// ============================================================
// Read file, transcode from UTF-16 if BOM detected
// ============================================================

inline std::string read_to_string_transcode(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (data.size() >= 2) {
        // UTF-16 LE BOM: FF FE
        if (static_cast<uint8_t>(data[0]) == 0xFF && static_cast<uint8_t>(data[1]) == 0xFE) {
            std::string result;
            for (size_t i = 2; i + 1 < data.size(); i += 2) {
                uint16_t ch = static_cast<uint8_t>(data[i]) | (static_cast<uint8_t>(data[i + 1]) << 8);
                if (ch < 0x80) result.push_back(static_cast<char>(ch));
                else if (ch < 0x800) {
                    result.push_back(static_cast<char>(0xC0 | (ch >> 6)));
                    result.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
                } else {
                    result.push_back(static_cast<char>(0xE0 | (ch >> 12)));
                    result.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
                    result.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
                }
            }
            return result;
        }
    }
    return data;
}

} // namespace yv::fs_util
