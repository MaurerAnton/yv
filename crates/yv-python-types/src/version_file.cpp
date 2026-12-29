#include "yv/python_types/version_file.hpp"
#include "yv/fs.hpp"
#include "yv/static.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace yv::python {

namespace {

std::string_view trim_line(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

} // namespace

PythonVersionFile::PythonVersionFile(std::filesystem::path path) : path_(std::move(path)) {}

std::optional<std::filesystem::path> PythonVersionFile::find_in_directory(
    const std::filesystem::path& dir, const DiscoveryOptions& options) {
    auto p_ver = dir / std::string(PYTHON_VERSION_FILENAME);
    auto p_vers = dir / std::string(PYTHON_VERSIONS_FILENAME);
    std::error_code ec;
    if (options.preference == FilePreference::Versions) {
        if (std::filesystem::is_regular_file(p_vers, ec)) return p_vers;
        if (std::filesystem::is_regular_file(p_ver, ec)) return p_ver;
    } else {
        if (std::filesystem::is_regular_file(p_ver, ec)) return p_ver;
        if (std::filesystem::is_regular_file(p_vers, ec)) return p_vers;
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> PythonVersionFile::find_nearest(
    const std::filesystem::path& path, const DiscoveryOptions& options) {
    if (options.no_local) return std::nullopt;
    std::error_code ec;
    auto cur = std::filesystem::weakly_canonical(path, ec);
    if (ec) cur = path;
    while (!cur.empty()) {
        if (auto found = find_in_directory(cur, options)) return found;
        if (options.stop_discovery_at && cur == *options.stop_discovery_at) break;
        auto parent = cur.parent_path();
        if (parent == cur) break;
        cur = parent;
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> PythonVersionFile::find_global(const DiscoveryOptions& options) {
    if (!config_discovery_enabled(options.config_discovery)) return std::nullopt;
    std::filesystem::path config_dir;
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && xdg[0] != '\0') {
        config_dir = std::filesystem::path(xdg) / "uv";
    } else if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
        config_dir = std::filesystem::path(home) / ".config" / "uv";
    } else {
        return std::nullopt;
    }
    return find_in_directory(config_dir, options);
}

std::optional<PythonVersionFile> PythonVersionFile::discover(
    const std::filesystem::path& working_directory, const DiscoveryOptions& options) {
    if (auto local = find_nearest(working_directory, options)) {
        return try_from_path(*local);
    }
    if (auto glob = find_global(options)) {
        return try_from_path(*glob);
    }
    return std::nullopt;
}

std::optional<PythonVersionFile> PythonVersionFile::try_from_path(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return std::nullopt;
    std::ifstream ifs(path);
    if (!ifs) return std::nullopt;

    PythonVersionFile file(path);
    std::string line;
    while (std::getline(ifs, line)) {
        auto trimmed = trim_line(line);
        if (trimmed.empty() || trimmed.front() == '#') continue;
        // Обрезаем встроенный комментарий `# ...`
        if (auto hash = trimmed.find('#'); hash != std::string_view::npos) {
            trimmed = trim_line(trimmed.substr(0, hash));
        }
        if (!trimmed.empty()) {
            file.versions_.push_back(PythonRequest::parse(trimmed));
        }
    }
    return file;
}

std::optional<PythonVersionFile> PythonVersionFile::global() {
    if (auto glob = find_global(DiscoveryOptions{})) {
        return try_from_path(*glob);
    }
    return std::nullopt;
}

PythonVersionFile PythonVersionFile::pin(const std::filesystem::path& dir,
                                         const PythonRequest& request) {
    return pin_versions(dir, {request});
}

PythonVersionFile PythonVersionFile::pin_versions(const std::filesystem::path& dir,
                                                  const std::vector<PythonRequest>& requests) {
    auto filename = (requests.size() > 1) ? PYTHON_VERSIONS_FILENAME : PYTHON_VERSION_FILENAME;
    PythonVersionFile file(dir / std::string(filename));
    file.versions_ = requests;
    file.write();
    return file;
}

std::string PythonVersionFile::file_name() const { return path_.filename().string(); }

bool PythonVersionFile::is_global() const {
    auto glob = find_global(DiscoveryOptions{});
    return glob && *glob == path_;
}

const PythonRequest* PythonVersionFile::version() const noexcept {
    return versions_.empty() ? nullptr : &versions_.front();
}

std::optional<PythonRequest> PythonVersionFile::into_version() const {
    if (versions_.empty()) return std::nullopt;
    return versions_.front();
}

PythonVersionFile PythonVersionFile::with_versions(std::vector<PythonRequest> versions) const {
    PythonVersionFile copy(path_);
    copy.versions_ = std::move(versions);
    return copy;
}

void PythonVersionFile::pin(const PythonRequest& request) const {
    with_versions({request}).write();
}

void PythonVersionFile::write() const {
    std::ostringstream oss;
    for (const auto& req : versions_) {
        oss << req.to_canonical_string() << '\n';
    }
    yv::fs_util::write_atomic(path_, oss.str());
}

} // namespace yv::python
