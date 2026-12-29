#include "yv/fs.hpp"
#include "yv/static.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <iostream>
#include <random>
#include <sstream>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/fiemap.h>
#include <linux/fs.h>
#include <sys/ioctl.h>
#endif

namespace yv::fs_util {

// ============================================================
// CWD и Simplified
// ============================================================

const fs::path& current_dir() {
    static const fs::path cwd = []() {
        std::error_code ec;
        auto p = fs::current_path(ec);
        if (ec) {
            std::cerr << "Current directory does not exist\n";
            return fs::path(".");
        }
        return p;
    }();
    return cwd;
}

fs::path simplified(const fs::path& p) {
#ifdef _WIN32
    std::string s = p.string();
    if (s.starts_with("\\\\?\\")) return fs::path(s.substr(4));
#endif
    return p;
}

std::string simplified_display(const fs::path& p) {
    return simplified(p).string();
}

fs::path simple_canonicalize(const fs::path& p) {
    std::error_code ec;
    auto canon = fs::canonical(p, ec);
    if (ec) {
        auto abs_p = absolutize_path(p);
        if (fs::exists(abs_p, ec)) return abs_p;
        return p;
    }
    return simplified(canon);
}

std::string user_display(const fs::path& p) {
    auto s = simplified(p);
    std::error_code ec;
    auto cwd = fs::current_path(ec);
    if (!ec) {
        // Отображаем как ".", если путь совпадает с CWD.
        if (s == cwd) return ".";
        auto rel = fs::relative(s, cwd, ec);
        if (!ec && !rel.empty() && rel.string().size() < s.string().size())
            return rel.string();
    }
    if (s.has_root_path() && s.root_path() == s) return s.string();
    return s.string();
}

std::string user_display_from(const fs::path& p, const fs::path& base) {
    auto s = simplified(p);
    if (s == base) return ".";
    auto rel = relative_to(s, base);
    if (rel.has_value() && !rel->empty()) {
        return rel->string();
    }
    return user_display(p);
}

std::string portable_display(const fs::path& p) {
    std::string disp = user_display(p);
    std::replace(disp.begin(), disp.end(), '\\', '/');
    return disp;
}

// ============================================================
// Нормализация и относительные пути
// ============================================================

fs::path normalize_path(const fs::path& p) {
    fs::path result;
    for (const auto& part : p) {
        if (part == ".") continue;
        if (part == "..") {
            if (result.empty() || result == result.root_path()) {
                result /= part;
            } else if (result.filename() == "..") {
                result /= part;
            } else {
                result = result.parent_path();
            }
        } else {
            result /= part;
        }
    }
    return result;
}

std::optional<fs::path> normalize_absolute_path(const fs::path& p) {
    fs::path result;
    auto root = p.root_path();
    bool has_root = !root.empty();
    if (has_root) {
        result = root;
    }
    for (const auto& part : p) {
        if (part == root || part == "/" || part == ".") continue;
        if (part == "..") {
            if (result.empty() || result == result.root_path()) {
                return std::nullopt;
            }
            result = result.parent_path();
        } else {
            result /= part;
        }
    }
    if (has_root && result.empty()) {
        result = root;
    }
    return result;
}

std::optional<fs::path> normalize_path_under(const fs::path& path, const fs::path& root) {
    fs::path npath = normalize_path(path);
    fs::path nroot = normalize_path(root);
    if (nroot.empty() || npath == nroot) {
        return std::nullopt;
    }
    auto it_p = npath.begin();
    auto it_r = nroot.begin();
    for (; it_r != nroot.end(); ++it_r, ++it_p) {
        if (it_p == npath.end() || *it_p != *it_r) {
            return std::nullopt;
        }
    }
    return npath;
}

std::optional<fs::path> relative_to(const fs::path& path, const fs::path& base) {
    fs::path npath = normalize_path(simplified(path));
    fs::path nbase = normalize_path(simplified(base));

    // Сравниваем компоненты путей.
    std::vector<fs::path> p_comps;
    for (const auto& c : npath) p_comps.push_back(c);
    std::vector<fs::path> b_comps;
    for (const auto& c : nbase) b_comps.push_back(c);

    // Если корни различаются (Unix vs Windows или разные диски) — невозможно.
    if (npath.is_absolute() != nbase.is_absolute()) {
        return std::nullopt;
    }
    if (npath.has_root_path() && nbase.has_root_path() &&
        npath.root_path() != nbase.root_path()) {
        return std::nullopt;
    }

    std::size_t common = 0;
    while (common < p_comps.size() && common < b_comps.size() &&
           p_comps[common] == b_comps[common]) {
        ++common;
    }

    if (npath.is_relative() && nbase.is_relative() && common == 0 &&
        !p_comps.empty() && !b_comps.empty()) {
        // Для относительных путей с общим префиксом "" (common==0 допустим)
    }

    fs::path result;
    for (std::size_t i = common; i < b_comps.size(); ++i) {
        result /= "..";
    }
    for (std::size_t i = common; i < p_comps.size(); ++i) {
        result /= p_comps[i];
    }
    return result;
}

fs::path absolutize_path(const fs::path& p) {
    if (p.is_absolute()) {
        return normalize_path(p);
    }
    return normalize_path(current_dir() / p);
}

fs::path try_relative_to_if(const fs::path& path, const fs::path& base, bool should_relativize) {
    if (should_relativize) {
        auto rel = relative_to(path, base);
        if (rel.has_value()) return *rel;
    }
    return absolutize_path(path);
}

std::optional<fs::path> find_git_repository_root(const fs::path& path) {
    fs::path cur = absolutize_path(path);
    while (true) {
        std::error_code ec;
        if (fs::exists(cur / ".git", ec) && !ec) {
            return cur;
        }
        auto parent = cur.parent_path();
        if (parent == cur || parent.empty()) {
            break;
        }
        cur = parent;
    }
    return std::nullopt;
}

// ============================================================
// Проверки идентичности и свойств
// ============================================================

std::optional<bool> is_same_file_allow_missing(const fs::path& left, const fs::path& right) {
    if (left == right) return true;
    std::error_code ec;
    if (fs::equivalent(left, right, ec) && !ec) return true;
    if (!ec) return false;

    // Сравниваем родительские каталоги, если один из файлов ещё не создан.
    auto lp = left.parent_path();
    auto rp = right.parent_path();
    if (!lp.empty() && !rp.empty()) {
        if (fs::equivalent(lp, rp, ec) && !ec) {
            return left.filename() == right.filename();
        }
    }
    return std::nullopt;
}

uint64_t hardlink_count(const fs::path& path) {
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0) {
        throw fs::filesystem_error("hardlink_count", path, std::error_code(errno, std::system_category()));
    }
    return static_cast<uint64_t>(st.st_nlink);
}

bool is_temporary(const fs::path& p) {
    return p.filename().string().starts_with(".tmp");
}

bool is_virtualenv_base(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(path / "pyvenv.cfg", ec) && !ec;
}

bool is_virtualenv_executable(const fs::path& executable) {
    auto parent = executable.parent_path();
    if (parent.empty()) return false;
    auto grandparent = parent.parent_path();
    if (grandparent.empty()) return false;
    return is_virtualenv_base(grandparent);
}

fs::path read_venv_redirect(const fs::path& path) {
    std::error_code ec;
    fs::path physical = fs::canonical(path, ec);
    fs::path read_path = ec ? path : physical;

    std::ifstream in(read_path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to read virtual environment redirect file `" +
                                 user_display(path) + "`");
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    std::string contents = oss.str();
    if (contents.size() >= 2 && contents.substr(contents.size() - 2) == "\r\n") {
        contents.resize(contents.size() - 2);
    } else if (!contents.empty() && contents.back() == '\n') {
        contents.pop_back();
    }

    if (contents.empty()) {
        throw std::runtime_error("Virtual environment redirect file at `" +
                                 user_display(path) + "` is empty");
    }

    fs::path target(contents);
    if (target.is_absolute()) {
        return target;
    }
    if (ec) {
        throw fs::filesystem_error("read_venv_redirect", path, ec);
    }
    return simplified(physical.parent_path()) / target;
}

// ============================================================
// LockedFile (POSIX flock)
// ============================================================

namespace {

std::chrono::seconds lock_timeout_from_env() {
    const char* raw = std::getenv(yv::statics::EnvVars::UV_LOCK_TIMEOUT.data());
    if (!raw || raw[0] == '\0') {
        raw = std::getenv(yv::statics::EnvVars::YV_LOCK_TIMEOUT.data());
    }
    if (raw && raw[0] != '\0') {
        try {
            std::size_t idx = 0;
            std::string s(raw);
            unsigned long secs = std::stoul(s, &idx);
            if (idx == s.size()) {
                return std::chrono::seconds(secs);
            }
        } catch (...) {
        }
    }
    return std::chrono::seconds(300); // 5 минут по умолчанию как в uv
}

int open_lock_file(const fs::path& path) {
    if (path.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
    }
    int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0666);
    if (fd < 0) {
        throw LockedFileError(LockedFileError::Kind::Io,
                              "Could not open lock file `" + user_display(path) +
                                  "`: " + std::strerror(errno),
                              "", path, std::chrono::seconds{0}, errno);
    }
    // Аналог uv: переустанавливаем права 0666 если файл только что создан с другим umask.
    ::fchmod(fd, 0666);
    return fd;
}

} // anonymous namespace

const char* locked_file_mode_name(LockedFileMode mode) {
    return mode == LockedFileMode::Shared ? "shared" : "exclusive";
}

LockedFile::~LockedFile() {
    unlock();
}

LockedFile::LockedFile(LockedFile&& other) noexcept
    : fd_(other.fd_), path_(std::move(other.path_)), mode_(other.mode_) {
    other.fd_ = -1;
}

LockedFile& LockedFile::operator=(LockedFile&& other) noexcept {
    if (this != &other) {
        unlock();
        fd_ = other.fd_;
        path_ = std::move(other.path_);
        mode_ = other.mode_;
        other.fd_ = -1;
    }
    return *this;
}

void LockedFile::unlock() {
    if (fd_ >= 0) {
        ::flock(fd_, LOCK_UN);
        ::close(fd_);
        fd_ = -1;
    }
}

LockedFile LockedFile::acquire(const fs::path& path,
                               LockedFileMode mode,
                               const std::string& resource) {
    int fd = open_lock_file(path);
    int op = (mode == LockedFileMode::Shared ? LOCK_SH : LOCK_EX) | LOCK_NB;

    // Сначала неблокирующая попытка — если свободно, возвращаем сразу.
    if (::flock(fd, op) == 0) {
        LockedFile lf;
        lf.fd_ = fd;
        lf.path_ = path;
        lf.mode_ = mode;
        return lf;
    }

    if (errno != EWOULDBLOCK && errno != EAGAIN) {
        int err = errno;
        ::close(fd);
        throw LockedFileError(LockedFileError::Kind::Lock,
                              "Could not acquire lock for `" + resource + "` at `" +
                                  user_display(path) + "`: " + std::strerror(err),
                              resource, path, std::chrono::seconds{0}, err);
    }

    // Файл занят: ждём с таймаутом, опрашивая flock с интервалом.
    const auto timeout = lock_timeout_from_env();
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    int blocking_op = (mode == LockedFileMode::Shared ? LOCK_SH : LOCK_EX) | LOCK_NB;

    while (std::chrono::steady_clock::now() < deadline) {
        int rc = ::flock(fd, blocking_op);
        if (rc == 0) {
            LockedFile lf;
            lf.fd_ = fd;
            lf.path_ = path;
            lf.mode_ = mode;
            return lf;
        }
        if (errno != EWOULDBLOCK && errno != EAGAIN && errno != EINTR) {
            int err = errno;
            ::close(fd);
            throw LockedFileError(LockedFileError::Kind::Lock,
                                  "Could not acquire lock for `" + resource + "` at `" +
                                      user_display(path) + "`: " + std::strerror(err),
                                  resource, path, timeout, err);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }

    ::close(fd);
    std::ostringstream msg;
    msg << "Timeout (" << timeout.count() << "s) when waiting for lock on `"
        << resource << "` at `" << user_display(path)
        << "`, is another uv process running? You can set `UV_LOCK_TIMEOUT` to increase the timeout.";
    throw LockedFileError(LockedFileError::Kind::Timeout, msg.str(), resource, path, timeout, ETIMEDOUT);
}

std::optional<LockedFile> LockedFile::acquire_no_wait(const fs::path& path,
                                                      LockedFileMode mode,
                                                      const std::string& /*resource*/) {
    int fd = -1;
    try {
        fd = open_lock_file(path);
    } catch (...) {
        return std::nullopt;
    }
    int op = (mode == LockedFileMode::Shared ? LOCK_SH : LOCK_EX) | LOCK_NB;
    if (::flock(fd, op) == 0) {
        LockedFile lf;
        lf.fd_ = fd;
        lf.path_ = path;
        lf.mode_ = mode;
        return lf;
    }
    ::close(fd);
    return std::nullopt;
}

// ============================================================
// Атомарные записи и повторы
// ============================================================

fs::path tempfile_in(const fs::path& dir) {
    static std::atomic<uint64_t> counter{0};
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist;
    fs::path base_dir = dir.empty() ? fs::path(".") : dir;
    for (int attempt = 0; attempt < 64; ++attempt) {
        uint64_t c = counter.fetch_add(1, std::memory_order_relaxed);
        std::string name = ".tmp_" + std::to_string(c) + "_" + std::to_string(dist(gen));
        fs::path candidate = base_dir / name;
        std::error_code ec;
        if (!fs::exists(candidate, ec)) {
            return candidate;
        }
    }
    return base_dir / (".tmp_" + std::to_string(counter.fetch_add(1)));
}

NamedTempFile::NamedTempFile(const fs::path& dir)
    : path_(tempfile_in(dir)), owned_(true) {
    std::error_code ec;
    if (path_.has_parent_path()) {
        fs::create_directories(path_.parent_path(), ec);
    }
    // Создаём временный файл эксклюзивно с правами 0666 (с учётом umask).
    for (int attempt = 0; attempt < 16; ++attempt) {
        int fd = ::open(path_.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        if (fd >= 0) {
            ::close(fd);
            return;
        }
        if (errno == EEXIST) {
            path_ = tempfile_in(dir);
            continue;
        }
        throw fs::filesystem_error("NamedTempFile", path(),
                                   std::error_code(errno, std::system_category()));
    }
    throw fs::filesystem_error("NamedTempFile", path(), std::make_error_code(std::errc::file_exists));
}

NamedTempFile::~NamedTempFile() {
    if (owned_ && !path_.empty()) {
        std::error_code ec;
        fs::remove(path_, ec);
    }
}

NamedTempFile::NamedTempFile(NamedTempFile&& other) noexcept
    : path_(std::move(other.path_)), owned_(other.owned_) {
    other.owned_ = false;
}

NamedTempFile& NamedTempFile::operator=(NamedTempFile&& other) noexcept {
    if (this != &other) {
        if (owned_ && !path_.empty()) {
            std::error_code ec;
            fs::remove(path_, ec);
        }
        path_ = std::move(other.path_);
        owned_ = other.owned_;
        other.owned_ = false;
    }
    return *this;
}

void NamedTempFile::write(std::string_view data) {
    std::ofstream out(path_, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw fs::filesystem_error("NamedTempFile::write", path_,
                                   std::make_error_code(std::errc::io_error));
    }
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.flush();
    if (!out) {
        throw fs::filesystem_error("NamedTempFile::write", path_,
                                   std::make_error_code(std::errc::io_error));
    }
}

void NamedTempFile::flush() {
    // Все данные уже сброшены в write(); оставляем метод для API-совместимости.
}

bool NamedTempFile::persist(const fs::path& target, std::error_code* ec) {
    std::error_code local_ec;
    fs::rename(path_, target, local_ec);
    if (local_ec) {
        if (ec) *ec = local_ec;
        return false;
    }
    owned_ = false;
    path_.clear();
    if (ec) ec->clear();
    return true;
}

fs::path NamedTempFile::release() {
    owned_ = false;
    return path_;
}

void write_atomic(const fs::path& path, std::string_view data) {
    std::error_code ec;
    if (!write_atomic_sync(path, data, &ec)) {
        throw fs::filesystem_error("write_atomic", path, ec);
    }
}

bool write_atomic_sync(const fs::path& path, std::string_view data, std::error_code* ec) {
    try {
        fs::path parent = path.has_parent_path() ? path.parent_path() : fs::path(".");
        NamedTempFile tmp(parent);
        tmp.write(data);
        tmp.flush();
        return tmp.persist(path, ec);
    } catch (const std::exception& e) {
        if (ec) *ec = std::make_error_code(std::errc::io_error);
        return false;
    }
}

void write_atomic_preserve(const fs::path& path, std::string_view data) {
    fs::path resolved = path;
    std::error_code ec;

    // Проходим по возможным симлинкам, сохраняя права целевого файла.
    std::optional<fs::perms> existing_perms;
    for (int depth = 0; depth < 32; ++depth) {
        auto st = fs::symlink_status(resolved, ec);
        if (st.type() == fs::file_type::not_found) {
            break;
        }
        if (ec) {
            throw fs::filesystem_error("write_atomic_preserve", resolved, ec);
        }
        if (fs::is_symlink(st)) {
            std::error_code cec;
            auto canon = fs::canonical(resolved, cec);
            if (!cec) {
                resolved = canon;
            } else {
                auto target = fs::read_symlink(resolved, ec);
                if (ec) throw fs::filesystem_error("write_atomic_preserve", resolved, ec);
                resolved = resolved.parent_path() / target;
            }
            continue;
        }
        if (fs::is_regular_file(st)) {
            existing_perms = st.permissions();
            break;
        }
        throw std::invalid_argument("Cannot atomically replace `" + resolved.string() +
                                    "`: not a regular file");
    }

    fs::path parent = resolved.has_parent_path() ? resolved.parent_path() : fs::path(".");
    NamedTempFile tmp(parent);
    tmp.write(data);
    tmp.flush();
    if (existing_perms.has_value()) {
        fs::permissions(tmp.path(), *existing_perms, ec);
    }
    if (!tmp.persist(resolved, &ec)) {
        throw fs::filesystem_error("write_atomic_preserve", resolved, ec);
    }
}

void write_new_or_replace(const fs::path& path, std::string_view data) {
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd >= 0) {
        const char* ptr = data.data();
        std::size_t remaining = data.size();
        while (remaining > 0) {
            ssize_t n = ::write(fd, ptr, remaining);
            if (n < 0) {
                if (errno == EINTR) continue;
                int err = errno;
                ::close(fd);
                throw fs::filesystem_error("write_new_or_replace", path,
                                           std::error_code(err, std::system_category()));
            }
            ptr += n;
            remaining -= static_cast<std::size_t>(n);
        }
        ::close(fd);
        return;
    }
    if (errno == EEXIST) {
        write_atomic(path, data);
        return;
    }
    throw fs::filesystem_error("write_new_or_replace", path,
                               std::error_code(errno, std::system_category()));
}

void copy_atomic(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    if (!copy_atomic_sync(from, to, &ec)) {
        throw fs::filesystem_error("copy_atomic", from, to, ec);
    }
}

bool copy_atomic_sync(const fs::path& from, const fs::path& to, std::error_code* ec) {
    std::error_code local_ec;
    auto st = fs::status(from, local_ec);
    if (local_ec) {
        if (ec) *ec = local_ec;
        return false;
    }
    if (!fs::is_regular_file(st)) {
        if (ec) *ec = std::make_error_code(std::errc::invalid_argument);
        return false;
    }

    fs::path parent = to.has_parent_path() ? to.parent_path() : fs::path(".");
    try {
        NamedTempFile tmp(parent);
        fs::copy_file(from, tmp.path(), fs::copy_options::overwrite_existing, local_ec);
        if (local_ec) {
            if (ec) *ec = local_ec;
            return false;
        }
        // Сохраняем права исходного файла (снимаем возможное ограничение umask).
        fs::permissions(tmp.path(), st.permissions(), local_ec);
        return tmp.persist(to, ec);
    } catch (...) {
        if (ec) *ec = std::make_error_code(std::errc::io_error);
        return false;
    }
}

void rename_with_retry(const fs::path& from, const fs::path& to, int max_retries) {
    for (int i = 0; i < max_retries; ++i) {
        std::error_code ec;
        fs::rename(from, to, ec);
        if (!ec) return;
        if (ec != std::errc::permission_denied) {
            throw fs::filesystem_error("rename_with_retry", from, to, ec);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10 * (1 << i)));
    }
    fs::rename(from, to);
}

void persist_with_retry(const fs::path& from, const fs::path& to, int max_retries) {
    std::error_code ec;
    if (!persist_with_retry_sync(from, to, max_retries, &ec)) {
        throw fs::filesystem_error("persist_with_retry", from, to, ec);
    }
}

bool persist_with_retry_sync(const fs::path& from, const fs::path& to, int max_retries,
                             std::error_code* ec) {
    for (int i = 0; i < max_retries; ++i) {
        std::error_code local_ec;
        fs::rename(from, to, local_ec);
        if (!local_ec) {
            if (ec) ec->clear();
            return true;
        }
        if (local_ec != std::errc::permission_denied) {
            if (ec) *ec = local_ec;
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10 * (1 << i)));
    }
    std::error_code last_ec;
    fs::rename(from, to, last_ec);
    if (last_ec) {
        if (ec) *ec = last_ec;
        return false;
    }
    if (ec) ec->clear();
    return true;
}

bool with_retry_sync(const fs::path& /*from*/, const fs::path& /*to*/,
                     const std::string& /*operation_name*/,
                     const std::function<bool()>& operation,
                     std::error_code* ec) {
    for (int i = 0; i < 10; ++i) {
        if (operation()) {
            if (ec) ec->clear();
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10 * (1 << i)));
    }
    bool ok = operation();
    if (!ok && ec) *ec = std::make_error_code(std::errc::io_error);
    return ok;
}

// ============================================================
// Копирование, клонирование и жёсткие ссылки
// ============================================================

void copy_dir_all(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::create_directories(dst, ec);
    if (ec) {
        throw fs::filesystem_error("copy_dir_all", dst, ec);
    }
    for (const auto& entry : fs::directory_iterator(src)) {
        const auto& p = entry.path();
        const auto target = dst / p.filename();
        auto st = entry.symlink_status();
        if (fs::is_directory(st)) {
            copy_dir_all(p, target);
        } else {
            fs::copy_file(p, target, fs::copy_options::overwrite_existing);
        }
    }
}

bool clone_file(const fs::path& src, const fs::path& dst) {
    // Попытка 1: copy-on-write reflink через Linux FICLONE ioctl.
#ifdef __linux__
    {
        int sfd = ::open(src.c_str(), O_RDONLY | O_CLOEXEC);
        if (sfd >= 0) {
            struct stat st {};
            if (::fstat(sfd, &st) == 0) {
                int dfd = ::open(dst.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, st.st_mode & 0777);
                if (dfd >= 0) {
                    if (::ioctl(dfd, FICLONE, sfd) == 0) {
                        ::close(dfd);
                        ::close(sfd);
                        return true;
                    }
                    ::close(dfd);
                    std::error_code ec;
                    fs::remove(dst, ec);
                }
            }
            ::close(sfd);
        }
    }
#endif

    // Попытка 2: жёсткая ссылка (hardlink), если на том же ФС.
    if (::link(src.c_str(), dst.c_str()) == 0) {
        return false;
    }

    // Попытка 3: полное копирование с сохранением прав.
    std::error_code ec;
    fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        throw fs::filesystem_error("clone_file", src, dst, ec);
    }
    return false;
}

void hardlink_or_copy(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::remove(dst, ec);
    if (::link(src.c_str(), dst.c_str()) == 0) {
        return;
    }
    fs::copy_file(src, dst, fs::copy_options::overwrite_existing);
}

void symlink_or_copy(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::remove(dst, ec);
    fs::create_symlink(src, dst, ec);
    if (!ec) return;
    fs::copy(src, dst, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
}

void symlink_or_copy_file(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
#ifdef _WIN32
    fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
#else
    fs::create_symlink(src, dst, ec);
#endif
    if (ec) {
        throw fs::filesystem_error("symlink_or_copy_file", src, dst, ec);
    }
}

void replace_symlink(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::create_symlink(src, dst, ec);
    if (!ec) return;
    if (ec != std::errc::file_exists) {
        throw fs::filesystem_error("replace_symlink", src, dst, ec);
    }
    // Атомарная замена через уникальную временную ссылку в том же каталоге.
    fs::path parent = dst.has_parent_path() ? dst.parent_path() : fs::path(".");
    fs::path temp = tempfile_in(parent);
    fs::create_symlink(src, temp, ec);
    if (ec) {
        throw fs::filesystem_error("replace_symlink", src, dst, ec);
    }
    fs::rename(temp, dst, ec);
    if (ec) {
        fs::remove(temp, ec);
        throw fs::filesystem_error("replace_symlink", src, dst, ec);
    }
}

void create_symlink(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::create_symlink(src, dst, ec);
    if (ec) {
        throw fs::filesystem_error("create_symlink", src, dst, ec);
    }
}

void remove_symlink(const fs::path& path) {
    std::error_code ec;
    fs::remove(path, ec);
    if (ec) {
        throw fs::filesystem_error("remove_symlink", path, ec);
    }
}

fs::path read_link(const fs::path& p) {
    std::error_code ec;
    auto target = fs::read_symlink(p, ec);
    if (ec) return {};
    return target;
}

void remove_virtualenv(const fs::path& location) {
    std::error_code ec;
    auto st = fs::symlink_status(location, ec);
    if (ec) {
        throw fs::filesystem_error("remove_virtualenv", location, ec);
    }
    if (!fs::is_directory(st)) {
        remove_symlink(location);
        return;
    }

    // pyvenv.cfg удаляется в конце (как в uv), чтобы окружение оставалось распознаваемым при ошибке.
    fs::path cfg = location / "pyvenv.cfg";
    for (const auto& entry : fs::directory_iterator(location)) {
        const auto& p = entry.path();
        if (p == cfg) continue;
        auto est = entry.symlink_status();
        if (fs::is_directory(est)) {
            rm_rf(p);
        } else {
            fs::remove(p, ec);
        }
    }
    fs::remove(cfg, ec);
    fs::remove_all(location, ec);
}

bool clear_virtualenv(const fs::path& location) {
    std::error_code ec;
    fs::path resolved = fs::canonical(location, ec);
    if (ec) resolved = location;
    bool cleared = false;
    auto st = fs::symlink_status(resolved, ec);
    if (!ec && st.type() != fs::file_type::not_found) {
        remove_virtualenv(resolved);
        cleared = true;
    }
    fs::create_directories(resolved, ec);
    if (ec) {
        throw fs::filesystem_error("clear_virtualenv", resolved, ec);
    }
    return cleared;
}

// ============================================================
// link_dir
// ============================================================

namespace {

LinkMode link_single_file(const fs::path& from, const fs::path& to, LinkMode mode,
                          bool merge,
                          const LinkPolicy* policy) {
    if ((mode == LinkMode::Hardlink || mode == LinkMode::Symlink) &&
        policy && policy->action(from) == LinkAction::Copy) {
        mode = LinkMode::Copy;
    }

    auto copy_with_merge = [&]() {
        if (merge) {
            copy_atomic_sync(from, to);
        } else {
            std::error_code ec;
            fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                throw fs::filesystem_error("link_dir::copy", from, to, ec);
            }
        }
    };

    auto overwrite_rename = [&](const fs::path& tmp_path) {
        std::error_code ec;
        fs::rename(tmp_path, to, ec);
        if (ec) {
            fs::remove(tmp_path, ec);
            if (merge) {
                copy_with_merge();
            } else {
                throw fs::filesystem_error("link_dir::rename", from, to, ec);
            }
        }
    };

    switch (mode) {
        case LinkMode::Clone: {
            // При merge пишем во временный файл и атомарно переименовываем.
            if (merge) {
                fs::path tmp = tempfile_in(to.parent_path());
                try {
                    clone_file(from, tmp);
                    overwrite_rename(tmp);
                    return LinkMode::Clone;
                } catch (...) {
                    std::error_code ec;
                    fs::remove(tmp, ec);
                }
            } else {
                try {
                    clone_file(from, to);
                    return LinkMode::Clone;
                } catch (const std::exception&) {
                    // Откат к Hardlink, затем Copy.
                }
            }
            // Фоллбэк Clone -> Hardlink -> Copy
            if (merge) {
                fs::path tmp = tempfile_in(to.parent_path());
                if (::link(from.c_str(), tmp.c_str()) == 0) {
                    overwrite_rename(tmp);
                    return LinkMode::Hardlink;
                }
                copy_with_merge();
                return LinkMode::Copy;
            }
            if (::link(from.c_str(), to.c_str()) == 0) {
                return LinkMode::Hardlink;
            }
            copy_with_merge();
            return LinkMode::Copy;
        }
        case LinkMode::Hardlink: {
            if (merge) {
                std::error_code ec;
                fs::create_directories(to.parent_path(), ec);
                fs::path tmp = tempfile_in(to.parent_path());
                if (::link(from.c_str(), tmp.c_str()) == 0) {
                    overwrite_rename(tmp);
                    return LinkMode::Hardlink;
                }
                copy_with_merge();
                return LinkMode::Copy;
            }
            if (::link(from.c_str(), to.c_str()) == 0) {
                return LinkMode::Hardlink;
            }
            copy_with_merge();
            return LinkMode::Copy;
        }
        case LinkMode::Symlink: {
            if (merge) {
                fs::path tmp = tempfile_in(to.parent_path());
                std::error_code ec;
                fs::create_symlink(from, tmp, ec);
                if (!ec) {
                    overwrite_rename(tmp);
                    return LinkMode::Symlink;
                }
                copy_with_merge();
                return LinkMode::Copy;
            }
            std::error_code ec;
            fs::create_symlink(from, to, ec);
            if (!ec) return LinkMode::Symlink;
            copy_with_merge();
            return LinkMode::Copy;
        }
        case LinkMode::Copy: {
            copy_with_merge();
            return LinkMode::Copy;
        }
    }
    return LinkMode::Copy;
}

} // anonymous namespace

LinkMode link_dir(const fs::path& src, const fs::path& dst, const LinkOptions& options) {
    std::error_code ec;
    bool dst_exists = fs::exists(dst, ec);
    if (dst_exists && options.on_existing_directory == OnExistingDirectory::Fail) {
        bool dst_empty = fs::is_directory(dst, ec) && fs::is_empty(dst, ec);
        if (!dst_empty) {
            throw fs::filesystem_error(
                "link_dir: destination already exists",
                src, dst, std::make_error_code(std::errc::file_exists));
        }
    }

    const bool merge = options.on_existing_directory == OnExistingDirectory::Merge;
    LinkMode last_mode = options.mode;

    fs::create_directories(dst, ec);
    if (ec) {
        throw fs::filesystem_error("link_dir::create_dir", dst, ec);
    }

    // Отложенные/последние элементы по политике.
    struct DeferredItem {
        fs::path from;
        fs::path to;
        bool is_dir;
    };
    std::vector<DeferredItem> deferred;
    std::vector<DeferredItem> last;

    for (const auto& entry : fs::directory_iterator(src)) {
        const fs::path& p = entry.path();
        const fs::path rel = fs::relative(p, src, ec);
        const fs::path target = dst / p.filename();
        auto st = entry.symlink_status();
        bool is_dir = fs::is_directory(st);

        if (options.policy) {
            auto ord = options.policy->order(p.filename(), is_dir);
            if (ord == LinkOrder::Deferred) {
                deferred.push_back({p, target, is_dir});
                continue;
            }
            if (ord == LinkOrder::Last) {
                last.push_back({p, target, is_dir});
                continue;
            }
        }

        if (is_dir) {
            LinkMode sub_mode = link_dir(p, target, options);
            last_mode = sub_mode;
        } else {
            last_mode = link_single_file(p, target, last_mode, merge, options.policy);
        }
    }

    auto process_remaining = [&](const std::vector<DeferredItem>& items) {
        for (const auto& item : items) {
            if (item.is_dir) {
                LinkMode sub_mode = link_dir(item.from, item.to, options);
                last_mode = sub_mode;
            } else {
                last_mode = link_single_file(item.from, item.to, last_mode, merge, options.policy);
            }
        }
    };
    process_remaining(deferred);
    process_remaining(last);

    return last_mode;
}

// ============================================================
// rm_rf, is_executable, make_executable, which
// ============================================================

namespace {

void make_writable_recursive(const fs::path& p) {
    std::error_code ec;
    auto st = fs::symlink_status(p, ec);
    if (ec) return;
    if (fs::is_symlink(st)) {
        // Не трогаем права у цели симлинка.
        return;
    }
    if (fs::is_directory(st)) {
        auto perms = st.permissions();
        fs::permissions(p, perms | fs::perms::owner_all, fs::perm_options::add, ec);
        for (const auto& entry : fs::directory_iterator(p, ec)) {
            if (ec) break;
            make_writable_recursive(entry.path());
        }
    } else if (fs::is_regular_file(st)) {
        auto perms = st.permissions();
        fs::permissions(p, perms | fs::perms::owner_write, fs::perm_options::add, ec);
    }
}

} // anonymous namespace

void rm_rf(const fs::path& path) {
    std::error_code ec;
    auto st = fs::symlink_status(path, ec);
    if (ec) {
        if (ec == std::errc::no_such_file_or_directory) return;
        throw fs::filesystem_error("rm_rf", path, ec);
    }
    if (st.type() == fs::file_type::not_found) {
        return;
    }
    if (fs::is_symlink(st)) {
        fs::remove(path, ec);
        if (ec) {
            throw fs::filesystem_error("rm_rf", path, ec);
        }
        return;
    }
    if (fs::is_directory(st)) {
        // Сначала снимаем read-only на вложенных файлах/каталогах, затем удаляем.
        make_writable_recursive(path);
        fs::remove_all(path, ec);
        if (ec) {
            throw fs::filesystem_error("rm_rf", path, ec);
        }
        return;
    }
    fs::remove(path, ec);
    if (ec) {
        throw fs::filesystem_error("rm_rf", path, ec);
    }
}

bool is_executable(const fs::path& p) {
#ifdef _WIN32
    std::error_code ec;
    auto st = fs::status(p, ec);
    if (ec) return false;
    if (fs::is_regular_file(st) || fs::is_symlink(st)) {
        std::string ext = p.extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return ext == ".exe" || ext == ".com" || ext == ".bat" || ext == ".cmd";
    }
    return false;
#else
    if (::access(p.c_str(), X_OK) != 0) {
        return false;
    }
    struct stat sb {};
    if (::stat(p.c_str(), &sb) != 0) {
        return false;
    }
    return S_ISREG(sb.st_mode) && ((sb.st_mode & 0111) != 0);
#endif
}

void make_executable(const fs::path& p) {
    std::error_code ec;
    auto cur = fs::status(p, ec).permissions();
    if (ec) {
        throw fs::filesystem_error("make_executable", p, ec);
    }
    fs::permissions(
        p,
        cur | fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
        fs::perm_options::add,
        ec);
    if (ec) {
        throw fs::filesystem_error("make_executable", p, ec);
    }
}

std::optional<fs::path> find_executable_in_dirs(std::string_view cmd,
                                                const std::vector<fs::path>& dirs) {
    if (cmd.empty()) return std::nullopt;
    fs::path cmd_path(cmd);
    if (cmd.find('/') != std::string_view::npos) {
        if (is_executable(cmd_path)) {
            return cmd_path;
        }
        return std::nullopt;
    }

    for (const auto& dir : dirs) {
        if (dir.empty()) continue;
        fs::path candidate = dir / cmd_path;
        if (is_executable(candidate)) {
            return candidate;
        }
#ifdef _WIN32
        for (const char* ext : {".exe", ".cmd", ".bat", ".com"}) {
            fs::path c2 = dir / (std::string(cmd) + ext);
            if (is_executable(c2)) return c2;
        }
#endif
    }
    return std::nullopt;
}

std::optional<fs::path> which(std::string_view cmd) {
    const char* path_env = std::getenv(yv::statics::EnvVars::PATH.data());
    std::vector<fs::path> dirs;
    if (path_env) {
        std::string_view pv(path_env);
        std::size_t start = 0;
        while (start <= pv.size()) {
            std::size_t sep = pv.find(':', start);
            if (sep == std::string_view::npos) {
                dirs.emplace_back(pv.substr(start));
                break;
            }
            dirs.emplace_back(pv.substr(start, sep - start));
            start = sep + 1;
        }
    }
    return find_executable_in_dirs(cmd, dirs);
}

std::vector<fs::path> which_all(std::string_view cmd) {
    std::vector<fs::path> results;
    if (cmd.empty()) return results;
    fs::path cmd_path(cmd);
    if (cmd.find('/') != std::string_view::npos) {
        if (is_executable(cmd_path)) {
            results.push_back(cmd_path);
        }
        return results;
    }
    const char* path_env = std::getenv(yv::statics::EnvVars::PATH.data());
    if (!path_env) return results;
    std::string_view pv(path_env);
    std::size_t start = 0;
    while (start <= pv.size()) {
        std::size_t sep = pv.find(':', start);
        std::string_view entry = (sep == std::string_view::npos)
            ? pv.substr(start)
            : pv.substr(start, sep - start);
        if (!entry.empty()) {
            fs::path candidate = fs::path(entry) / cmd_path;
            if (is_executable(candidate)) {
                results.push_back(candidate);
            }
        }
        if (sep == std::string_view::npos) break;
        start = sep + 1;
    }
    return results;
}

// ============================================================
// TempDir
// ============================================================

TempDir::TempDir(const fs::path& prefix) {
    std::error_code ec;
    fs::path base = fs::temp_directory_path(ec);
    if (ec || base.empty()) base = "/tmp";
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist;
    for (int i = 0; i < 32; ++i) {
        std::string name = std::string(prefix) + std::to_string(dist(gen));
        fs::path cand = base / name;
        if (fs::create_directories(cand, ec) && !ec) {
            path_ = cand;
            owned_ = true;
            return;
        }
    }
    throw fs::filesystem_error("TempDir", base, ec);
}

TempDir::TempDir(fs::path&& raw_path, bool own)
    : path_(std::move(raw_path)), owned_(own) {}

TempDir::~TempDir() {
    if (owned_ && !path_.empty()) {
        try {
            rm_rf(path_);
        } catch (...) {
        }
    }
}

TempDir::TempDir(TempDir&& other) noexcept
    : path_(std::move(other.path_)), owned_(other.owned_) {
    other.owned_ = false;
}

TempDir& TempDir::operator=(TempDir&& other) noexcept {
    if (this != &other) {
        if (owned_ && !path_.empty()) {
            try { rm_rf(path_); } catch (...) {}
        }
        path_ = std::move(other.path_);
        owned_ = other.owned_;
        other.owned_ = false;
    }
    return *this;
}

// ============================================================
// CACHEDIR.TAG, .gitignore, обход каталогов
// ============================================================

bool has_cachedir_tag(const fs::path& dir) {
    fs::path tag = dir / "CACHEDIR.TAG";
    std::error_code ec;
    auto st = fs::symlink_status(tag, ec);
    if (ec) return false;
    // По спецификации должен быть обычный файл (не симлинк).
    if (!fs::is_regular_file(st)) return false;

    std::ifstream f(tag, std::ios::binary);
    if (!f) return false;
    char buf[43];
    f.read(buf, sizeof(buf));
    if (f.gcount() != static_cast<std::streamsize>(sizeof(buf))) return false;
    return std::memcmp(buf, CACHEDIR_TAG_HEADER, sizeof(buf)) == 0;
}

void ensure_cache_dir_tag(const fs::path& dir) {
    fs::path tag = dir / "CACHEDIR.TAG";
    std::error_code ec;
    if (fs::exists(tag, ec) && !ec) return;

    int fd = ::open(tag.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd < 0) {
        if (errno == EEXIST) return;
        if (errno == EACCES && fs::exists(tag, ec)) return;
        throw fs::filesystem_error("ensure_cache_dir_tag", tag,
                                   std::error_code(errno, std::system_category()));
    }
    std::size_t len = sizeof(CACHEDIR_TAG_HEADER) - 1;
    ssize_t n = ::write(fd, CACHEDIR_TAG_HEADER, len);
    ::close(fd);
    if (n != static_cast<ssize_t>(len)) {
        throw fs::filesystem_error("ensure_cache_dir_tag", tag,
                                   std::make_error_code(std::errc::io_error));
    }
}

void write_gitignore(const fs::path& dir, std::string_view pattern) {
    write_atomic(dir / ".gitignore", pattern);
}

std::vector<fs::path> directories(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (!fs::exists(dir, ec)) return out;
    fs::directory_iterator it(dir, ec), end;
    if (ec) return out;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::error_code st_ec;
        if (it->symlink_status(st_ec).type() == fs::file_type::directory) {
            out.push_back(it->path());
        }
    }
    return out;
}

std::vector<fs::path> entries(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (!fs::exists(dir, ec)) return out;
    fs::directory_iterator it(dir, ec), end;
    if (ec) return out;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        out.push_back(it->path());
    }
    return out;
}

std::vector<fs::path> files(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (!fs::exists(dir, ec)) return out;
    fs::directory_iterator it(dir, ec), end;
    if (ec) return out;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::error_code st_ec;
        if (it->symlink_status(st_ec).type() == fs::file_type::regular) {
            out.push_back(it->path());
        }
    }
    return out;
}

// ============================================================
// URL, verbatim, Python, transcode, physical_space
// ============================================================

std::string normalize_url_path(std::string_view path) {
    std::string result;
    result.reserve(path.size());
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (path[i] == '%' && i + 2 < path.size()) {
            auto hex_val = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int hi = hex_val(path[i + 1]);
            int lo = hex_val(path[i + 2]);
            if (hi >= 0 && lo >= 0) {
                result.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        result.push_back(path[i]);
    }
#ifdef _WIN32
    if (!result.empty() && result[0] == '/') {
        result.erase(0, 1);
    }
    for (char& c : result) {
        if (c == '/') c = '\\';
    }
#endif
    return result;
}

bool is_windows_absolute_path(std::string_view path) {
    if (path.size() < 3) return false;
    unsigned char drive = static_cast<unsigned char>(path[0]);
    return std::isalpha(drive) && path[1] == ':' && (path[2] == '/' || path[2] == '\\');
}

std::string verbatim_path(const fs::path& p) {
#ifdef _WIN32
    auto s = p.string();
    if (s.starts_with("\\\\?\\")) return s;
    if (s.size() >= 2 && s[1] == ':') return "\\\\?\\" + s;
    if (s.starts_with("\\\\")) return "\\\\?\\UNC\\" + s.substr(2);
#endif
    return p.string();
}

std::string escape_for_python(const fs::path& p) {
#ifdef _WIN32
    auto s = p.string();
    std::string result = "\"";
    for (unsigned char c : s) {
        if (c == '\\') result += "\\\\";
        else if (c == '"') result += "\\\"";
        else if (c == '\n') result += "\\n";
        else if (c == '\r') result += "\\r";
        else if (c == '\t') result += "\\t";
        else result.push_back(static_cast<char>(c));
    }
    result += "\"";
    return result;
#else
    std::string raw = p.string();
    std::string escaped;
    escaped.reserve(raw.size() + 32);
    escaped += "__import__(\"os\").fsdecode(b\"";
    for (unsigned char c : raw) {
        if (c == '\\') escaped += "\\\\";
        else if (c == '"') escaped += "\\\"";
        else if (c == '\n') escaped += "\\n";
        else if (c == '\r') escaped += "\\r";
        else if (c == '\t') escaped += "\\t";
        else if (c < 0x20 || c >= 0x7f) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\x%02x", static_cast<unsigned>(c));
            escaped += buf;
        } else {
            escaped.push_back(static_cast<char>(c));
        }
    }
    escaped += "\")";
    return escaped;
#endif
}

std::string read_to_string_transcode(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());

    // UTF-16 LE BOM: FF FE
    if (data.size() >= 2 &&
        static_cast<uint8_t>(data[0]) == 0xFF &&
        static_cast<uint8_t>(data[1]) == 0xFE) {
        std::string result;
        for (std::size_t i = 2; i + 1 < data.size(); i += 2) {
            uint16_t ch = static_cast<uint8_t>(data[i]) |
                          (static_cast<uint16_t>(static_cast<uint8_t>(data[i + 1])) << 8);
            if (ch < 0x80) {
                result.push_back(static_cast<char>(ch));
            } else if (ch < 0x800) {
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

    // UTF-16 BE BOM: FE FF
    if (data.size() >= 2 &&
        static_cast<uint8_t>(data[0]) == 0xFE &&
        static_cast<uint8_t>(data[1]) == 0xFF) {
        std::string result;
        for (std::size_t i = 2; i + 1 < data.size(); i += 2) {
            uint16_t ch = (static_cast<uint16_t>(static_cast<uint8_t>(data[i])) << 8) |
                          static_cast<uint8_t>(data[i + 1]);
            if (ch < 0x80) {
                result.push_back(static_cast<char>(ch));
            } else if (ch < 0x800) {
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

    // UTF-8 BOM: EF BB BF (удаляем BOM)
    if (data.size() >= 3 &&
        static_cast<uint8_t>(data[0]) == 0xEF &&
        static_cast<uint8_t>(data[1]) == 0xBB &&
        static_cast<uint8_t>(data[2]) == 0xBF) {
        return data.substr(3);
    }

    return data;
}

bool supports_fine_grained_accounting() {
#if defined(__linux__) || defined(__APPLE__)
    return true;
#else
    return false;
#endif
}

uint64_t physical_space(const fs::path& path, std::error_code* ec) {
    struct stat sb {};
    if (::stat(path.c_str(), &sb) != 0) {
        if (ec) *ec = std::error_code(errno, std::system_category());
        return 0;
    }
    if (ec) ec->clear();
    if (!S_ISREG(sb.st_mode) || sb.st_nlink > 1) {
        return 0;
    }
#ifdef __linux__
    // FIEMAP для подсчёта физически занимаемых экстентов, если доступно.
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        constexpr uint32_t kMaxExtents = 32;
        std::vector<uint8_t> buf(sizeof(struct ::fiemap) + kMaxExtents * sizeof(struct ::fiemap_extent), 0);
        auto* fm = reinterpret_cast<struct ::fiemap*>(buf.data());
        fm->fm_start = 0;
        fm->fm_length = ~0ULL;
        fm->fm_extent_count = kMaxExtents;
        if (::ioctl(fd, FS_IOC_FIEMAP, fm) == 0) {
            uint64_t total = 0;
            bool ok = true;
            for (uint32_t i = 0; i < fm->fm_mapped_extents; ++i) {
                uint32_t flags = fm->fm_extents[i].fe_flags;
                if (flags & (FIEMAP_EXTENT_DELALLOC | FIEMAP_EXTENT_DATA_INLINE | FIEMAP_EXTENT_SHARED)) {
                    continue;
                }
                if (flags & (FIEMAP_EXTENT_UNKNOWN | FIEMAP_EXTENT_ENCODED | FIEMAP_EXTENT_NOT_ALIGNED)) {
                    ok = false;
                    break;
                }
                total += fm->fm_extents[i].fe_length;
            }
            ::close(fd);
            if (ok) {
                return total;
            }
            return static_cast<uint64_t>(sb.st_blocks) * 512ULL;
        }
        ::close(fd);
    }
#endif
    return static_cast<uint64_t>(sb.st_blocks) * 512ULL;
}

} // namespace yv::fs_util
