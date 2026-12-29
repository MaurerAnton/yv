#include "yv/install_wheel/linker.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace yv::install {

// ============================================================================
// LinkMode
// ============================================================================

const char* link_mode_name(LinkMode mode) noexcept {
    switch (mode) {
        case LinkMode::Clone: return "clone";
        case LinkMode::Copy: return "copy";
        case LinkMode::Hardlink: return "hardlink";
        case LinkMode::Symlink: return "symlink";
    }
    return "clone";
}

std::optional<LinkMode> link_mode_from_str(std::string_view s) noexcept {
    if (s == "clone") return LinkMode::Clone;
    if (s == "copy") return LinkMode::Copy;
    if (s == "hardlink") return LinkMode::Hardlink;
    if (s == "symlink") return LinkMode::Symlink;
    return std::nullopt;
}

yv::fs_util::LinkMode to_fs_link_mode(LinkMode mode) noexcept {
    switch (mode) {
        case LinkMode::Clone: return yv::fs_util::LinkMode::Clone;
        case LinkMode::Copy: return yv::fs_util::LinkMode::Copy;
        case LinkMode::Hardlink: return yv::fs_util::LinkMode::Hardlink;
        case LinkMode::Symlink: return yv::fs_util::LinkMode::Symlink;
    }
    return yv::fs_util::LinkMode::Clone;
}

LinkMode from_fs_link_mode(yv::fs_util::LinkMode mode) noexcept {
    switch (mode) {
        case yv::fs_util::LinkMode::Clone: return LinkMode::Clone;
        case yv::fs_util::LinkMode::Copy: return LinkMode::Copy;
        case yv::fs_util::LinkMode::Hardlink: return LinkMode::Hardlink;
        case yv::fs_util::LinkMode::Symlink: return LinkMode::Symlink;
    }
    return LinkMode::Clone;
}

// ============================================================================
// Locks
// ============================================================================

struct Locks::Impl {
    std::mutex map_mu;
    std::unordered_map<std::string, std::unique_ptr<std::mutex>> mutexes;
};

Locks::Locks() : impl_(std::make_shared<Impl>()) {}

std::unique_lock<std::mutex> Locks::lock_path(const fs::path& key) {
    std::string k = key.lexically_normal().generic_string();
    std::mutex* target = nullptr;
    {
        std::lock_guard<std::mutex> guard(impl_->map_mu);
        auto it = impl_->mutexes.find(k);
        if (it == impl_->mutexes.end()) {
            auto m = std::make_unique<std::mutex>();
            target = m.get();
            impl_->mutexes.emplace(std::move(k), std::move(m));
        } else {
            target = it->second.get();
        }
    }
    return std::unique_lock<std::mutex>(*target);
}

size_t Locks::tracked_count() const {
    std::lock_guard<std::mutex> guard(impl_->map_mu);
    return impl_->mutexes.size();
}

// ============================================================================
// ArchiveFileMetadata
// ============================================================================

namespace {

bool is_payload_path(const fs::path& path) {
    if (path.empty() || !path.has_filename()) return false;
    for (const auto& comp : path) {
        if (comp == "." || comp == ".." || comp == "/") return false;
    }
    fs::path parent = path.parent_path();
    while (!parent.empty() && parent != ".") {
        std::string ext = parent.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext == ".dist-info") return false;
        parent = parent.parent_path();
    }
    return true;
}

std::string lower_ext(const fs::path& p) {
    std::string ext = p.extension().string();
    if (!ext.empty() && ext[0] == '.') ext.erase(0, 1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

bool is_shared_library(fs::path path) {
    std::string ext = lower_ext(path);
    if (ext == "dylib" || ext == "dll" || ext == "pyd") {
        return true;
    }
    while (path.has_stem() && path.has_extension()) {
        std::string e = lower_ext(path);
        if (e == "so") return true;
        if (e.empty()) break;
        bool all_digits = std::all_of(e.begin(), e.end(),
                                      [](unsigned char c) { return std::isdigit(c) != 0; });
        if (!all_digits) break;
        path = path.stem();
    }
    return false;
}

} // namespace

ArchiveFileMetadata ArchiveFileMetadata::from_files(
    const std::vector<std::pair<fs::path, bool>>& files) {
    ArchiveFileMetadata meta;
    for (const auto& [path, executable] : files) {
        bool lib = is_shared_library(path);
        if (!executable && !lib) continue;
        if (!is_payload_path(path)) continue;
        if (executable) meta.executables.push_back(path);
        if (lib) meta.shared_libraries.push_back(path);
    }
    return meta;
}

std::vector<fs::path> ArchiveFileMetadata::binary_paths() const {
    std::vector<fs::path> out;
    std::unordered_set<std::string> seen;
    auto add = [&](const fs::path& p) {
        if (!is_payload_path(p)) return;
        std::string key = p.generic_string();
        if (seen.insert(key).second) {
            out.push_back(p);
        }
    };
    for (const auto& p : executables) add(p);
    for (const auto& p : shared_libraries) add(p);
    return out;
}

std::optional<ArchiveFileMetadata> ArchiveFileMetadata::read_from(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    ArchiveFileMetadata meta;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() > 2 && line[0] == 'X' && line[1] == '\t') {
            meta.executables.emplace_back(line.substr(2));
        } else if (line.size() > 2 && line[0] == 'L' && line[1] == '\t') {
            meta.shared_libraries.emplace_back(line.substr(2));
        }
    }
    return meta;
}

void ArchiveFileMetadata::write_to(const fs::path& path) const {
    std::ostringstream oss;
    for (const auto& p : executables) {
        oss << "X\t" << p.generic_string() << "\n";
    }
    for (const auto& p : shared_libraries) {
        oss << "L\t" << p.generic_string() << "\n";
    }
    yv::fs_util::write_atomic_sync(path, oss.str());
}

// ============================================================================
// Политика связывания wheel
// ============================================================================

namespace {

class WheelLinkPolicy final : public yv::fs_util::LinkPolicy {
public:
    WheelLinkPolicy(fs::path dist_info_name, fs::path data_dir_name)
        : dist_info_name_(std::move(dist_info_name)),
          data_dir_name_(std::move(data_dir_name)) {}

    yv::fs_util::LinkOrder order(const fs::path& name, bool is_dir) const override {
        std::string fname = name.filename().string();
        std::string stem = name.stem().string();
        bool is_customization = (fname == "sitecustomize" || fname == "usercustomize");

        bool is_startup_hook = false;
        if (is_dir) {
            is_startup_hook = is_customization;
        } else {
            std::string ext = lower_ext(name);
            if (ext == "pth" || ext == "start") {
                is_startup_hook = true;
            } else if (ext == "py" || ext == "pyc") {
                is_startup_hook = (stem == "sitecustomize" || stem == "usercustomize");
            }
        }

        if (is_startup_hook) return yv::fs_util::LinkOrder::Deferred;
        if (!is_dir) return yv::fs_util::LinkOrder::Serial;
        if (name == dist_info_name_) return yv::fs_util::LinkOrder::Last;

        std::string lower_name = fname;
        std::string lower_data = data_dir_name_.filename().string();
        std::transform(lower_name.begin(), lower_name.end(), lower_name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::transform(lower_data.begin(), lower_data.end(), lower_data.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower_name == lower_data || lower_ext(name) == "egg-info") {
            return yv::fs_util::LinkOrder::Serial;
        }
        return yv::fs_util::LinkOrder::Parallel;
    }

    yv::fs_util::LinkAction action(const fs::path& path) const override {
        // RECORD переписывается при установке, поэтому всегда копируется
        if (path.filename() == "RECORD") {
            return yv::fs_util::LinkAction::Copy;
        }
        return yv::fs_util::LinkAction::Default;
    }

private:
    fs::path dist_info_name_;
    fs::path data_dir_name_;
};

} // namespace

// ============================================================================
// link_wheel_files
// ============================================================================

LinkMode link_wheel_files(LinkMode link_mode,
                          const fs::path& site_packages,
                          const fs::path& wheel_dir,
                          const fs::path& dist_info_name,
                          const InstallState& state) {
    if (wheel_dir.empty() || !fs::exists(wheel_dir)) {
        throw std::runtime_error("Unpacked wheel directory does not exist: " + wheel_dir.string());
    }
    fs::create_directories(site_packages);

    // Имя каталога `.data` имеет форму `<dist>-<ver>.data`
    fs::path data_dir_name = dist_info_name;
    std::string dist_str = dist_info_name.filename().string();
    const std::string suffix = ".dist-info";
    if (dist_str.size() > suffix.size() &&
        dist_str.compare(dist_str.size() - suffix.size(), suffix.size(), suffix) == 0) {
        data_dir_name = dist_str.substr(0, dist_str.size() - suffix.size()) + ".data";
    }

    WheelLinkPolicy policy(dist_info_name.filename(), data_dir_name);

    yv::fs_util::LinkOptions opts(to_fs_link_mode(link_mode));
    opts.with_policy(&policy).with_on_existing_directory(yv::fs_util::OnExistingDirectory::Merge);

    // Захватить блокировку site-packages на время связывания
    auto guard = const_cast<Locks&>(state.locks).lock_path(site_packages);

    yv::fs_util::LinkMode used = yv::fs_util::link_dir(wheel_dir, site_packages, opts);
    LinkMode used_mode = from_fs_link_mode(used);

    if (used_mode == LinkMode::Clone) {
        if (state.hardlink_binaries && state.archive_metadata_dir.has_value()) {
            fs::path wheel_name = wheel_dir.filename();
            if (auto meta = ArchiveFileMetadata::read_from(*state.archive_metadata_dir / wheel_name)) {
                for (const auto& rel : meta->binary_paths()) {
                    fs::path src = wheel_dir / rel;
                    fs::path dst = site_packages / rel;
                    std::error_code ec;
                    fs::remove(dst, ec);
                    fs::create_hard_link(src, dst, ec);
                    if (!ec) {
                        continue;
                    }
                    // Фоллбэк: оставить клонированную копию
                }
            }
        }
        // Обновить mtime site-packages, чтобы CPython увидел новые модули
        std::error_code ec;
        fs::last_write_time(site_packages,
                            fs::file_time_type::clock::now(), ec);
    }

    return used_mode;
}

bool hardlinks_supported(const fs::path& test_dir) {
    std::error_code ec;
    fs::create_directories(test_dir, ec);
    fs::path probe_src = test_dir / ".yv_hardlink_probe_src";
    fs::path probe_dst = test_dir / ".yv_hardlink_probe_dst";
    fs::remove(probe_src, ec);
    fs::remove(probe_dst, ec);
    {
        std::ofstream out(probe_src, std::ios::binary | std::ios::trunc);
        out.put('x');
    }
    ec.clear();
    fs::create_hard_link(probe_src, probe_dst, ec);
    bool ok = !ec;
    fs::remove(probe_src, ec);
    fs::remove(probe_dst, ec);
    return ok;
}

} // namespace yv::install
