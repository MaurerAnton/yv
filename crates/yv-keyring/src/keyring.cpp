#include "yv/keyring.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace yv::keyring {

// ── UTF-8 validation (parity with Rust String::from_utf8) ────────────────

static bool is_valid_utf8(const uint8_t* data, std::size_t len) {
    std::size_t i = 0;
    while (i < len) {
        uint8_t c = data[i];
        if (c <= 0x7F) {
            ++i;
        } else if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= len) return false;
            uint8_t c1 = data[i + 1];
            if ((c1 & 0xC0) != 0x80) return false;
            uint32_t cp = ((c & 0x1F) << 6) | (c1 & 0x3F);
            if (cp < 0x80) return false; // overlong
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= len) return false;
            uint8_t c1 = data[i + 1];
            uint8_t c2 = data[i + 2];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) return false;
            uint32_t cp = ((c & 0x0F) << 12) | ((c1 & 0x3F) << 6) | (c2 & 0x3F);
            if (cp < 0x800) return false;
            if (cp >= 0xD800 && cp <= 0xDFFF) return false; // surrogates
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= len) return false;
            uint8_t c1 = data[i + 1];
            uint8_t c2 = data[i + 2];
            uint8_t c3 = data[i + 3];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) return false;
            uint32_t cp = ((c & 0x07) << 18) | ((c1 & 0x3F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
            if (cp < 0x10000 || cp > 0x10FFFF) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

std::string decode_password(const std::vector<uint8_t>& bytes) {
    if (!is_valid_utf8(bytes.data(), bytes.size())) {
        throw KeyringError(KeyringErrorKind::BadEncoding, "Data is not UTF-8 encoded", bytes);
    }
    return std::string(bytes.begin(), bytes.end());
}

// ── POSIX subprocess execution (pipe/fork/execvp/waitpid, zero std::system) ─

SubprocessOutput run_keyring_subprocess(
    const std::string& executable,
    const std::vector<std::string>& args,
    std::chrono::milliseconds timeout) {
    SubprocessOutput result;

    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    int devnull = ::open("/dev/null", O_RDONLY | O_CLOEXEC);

    if (::pipe(out_pipe) != 0) {
        result.diagnostic = std::string("pipe failed: ") + std::strerror(errno);
        if (devnull >= 0) ::close(devnull);
        return result;
    }
    if (::pipe(err_pipe) != 0) {
        result.diagnostic = std::string("pipe failed: ") + std::strerror(errno);
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        if (devnull >= 0) ::close(devnull);
        return result;
    }

    ::fcntl(out_pipe[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(err_pipe[0], F_SETFD, FD_CLOEXEC);

    std::vector<char*> argv;
    argv.reserve(args.size() + 2);
    argv.push_back(const_cast<char*>(executable.c_str()));
    for (const auto& a : args) {
        argv.push_back(const_cast<char*>(a.c_str()));
    }
    argv.push_back(nullptr);

    pid_t pid = ::fork();
    if (pid < 0) {
        result.diagnostic = std::string("fork failed: ") + std::strerror(errno);
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);
        if (devnull >= 0) ::close(devnull);
        return result;
    }

    if (pid == 0) {
        // Child process: setup stdio and execvp directly.
        if (devnull >= 0) {
            ::dup2(devnull, STDIN_FILENO);
            ::close(devnull);
        } else {
            ::close(STDIN_FILENO);
        }
        ::dup2(out_pipe[1], STDOUT_FILENO);
        ::dup2(err_pipe[1], STDERR_FILENO);

        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);

        ::execvp(argv[0], argv.data());
        _exit(127);
    }

    // Parent process.
    result.spawned = true;
    if (devnull >= 0) ::close(devnull);
    ::close(out_pipe[1]);
    ::close(err_pipe[1]);

    // Set both read ends non-blocking so we can poll them with a single deadline.
    ::fcntl(out_pipe[0], F_SETFL, O_NONBLOCK);
    ::fcntl(err_pipe[0], F_SETFL, O_NONBLOCK);

    bool out_open = true;
    bool err_open = true;
    auto deadline = std::chrono::steady_clock::now() + timeout;

    auto drain_pipe = [](int fd, std::string& dest) -> bool {
        char buf[4096];
        for (;;) {
            ssize_t n = ::read(fd, buf, sizeof(buf));
            if (n > 0) {
                dest.append(buf, static_cast<std::size_t>(n));
            } else if (n == 0) {
                return false; // EOF
            } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return true;
            } else if (errno == EINTR) {
                continue;
            } else {
                return false;
            }
        }
    };

    while (out_open || err_open) {
        auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            result.timed_out = true;
            break;
        }
        auto remaining_ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        int poll_ms = static_cast<int>(std::min<long long>(remaining_ms, 100));

        struct pollfd pfds[2];
        int nfds = 0;
        int out_idx = -1, err_idx = -1;
        if (out_open) {
            out_idx = nfds;
            pfds[nfds].fd = out_pipe[0];
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            ++nfds;
        }
        if (err_open) {
            err_idx = nfds;
            pfds[nfds].fd = err_pipe[0];
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            ++nfds;
        }

        int rc = ::poll(pfds, static_cast<nfds_t>(nfds), poll_ms);
        if (rc < 0) {
            if (errno == EINTR) continue;
            result.diagnostic = std::string("poll failed: ") + std::strerror(errno);
            break;
        }
        if (rc == 0) continue;

        if (out_idx >= 0 && (pfds[out_idx].revents & (POLLIN | POLLHUP | POLLERR))) {
            if (!drain_pipe(out_pipe[0], result.stdout_data)) {
                out_open = false;
            }
        }
        if (err_idx >= 0 && (pfds[err_idx].revents & (POLLIN | POLLHUP | POLLERR))) {
            if (!drain_pipe(err_pipe[0], result.stderr_data)) {
                err_open = false;
            }
        }
    }

    ::close(out_pipe[0]);
    ::close(err_pipe[0]);

    // Reap child process; if timed out, kill it.
    int status = 0;
    if (result.timed_out) {
        ::kill(pid, SIGKILL);
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        result.diagnostic = "Timed out waiting for `keyring` command";
        return result;
    }

    for (;;) {
        pid_t w = ::waitpid(pid, &status, WNOHANG);
        if (w == pid) break;
        if (w < 0 && errno != EINTR) {
            result.diagnostic = std::string("waitpid failed: ") + std::strerror(errno);
            return result;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            result.timed_out = true;
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            result.diagnostic = "Timed out waiting for `keyring` command";
            return result;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    if (WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
        result.success = (result.exit_code == 0);
    } else if (WIFSIGNALED(status)) {
        result.exit_code = -WTERMSIG(status);
        result.success = false;
        result.diagnostic = "`keyring` command terminated by signal " + std::to_string(WTERMSIG(status));
    }

    return result;
}

// ── KeyringProvider ───────────────────────────────────────────────────────

KeyringProvider::KeyringProvider(KeyringProviderType type, std::chrono::milliseconds timeout)
    : type_(type), timeout_(timeout) {}

KeyringProvider KeyringProvider::dummy(
    std::vector<std::tuple<std::string, std::string, std::string>> entries) {
    KeyringProvider provider(KeyringProviderType::Subprocess, std::chrono::milliseconds(1000));
    provider.mock_entries_ = std::move(entries);
    // Mark as mock by using an internal flag? We use executable_ empty to denote in-memory mock
    // while keeping type Disabled-like behavior? Better: distinguish via executable_ == "".
    // Actually we want dummy() to work even when backend isn't Subprocess. Let's encode mock by
    // storing entries and checking if mock_entries_ non-empty OR explicit dummy flag.
    // We need a clear dummy flag; let's reuse timeout_ == 0ms? No, cleaner: add bool mock_ in header?
    // To avoid modifying header awkwardly right now, store sentinel executable_ = "<dummy>" and
    // check it in fetch_service. That's quite clean.
    provider.executable_ = "<dummy>";
    return provider;
}

std::optional<Credentials> KeyringProvider::fetch_mock(std::string_view service_name,
                                                       std::optional<std::string_view> username) {
    for (const auto& [svc, user, pass] : mock_entries_) {
        if (svc == service_name && (!username.has_value() || *username == user)) {
            return Credentials{user, pass};
        }
    }
    return std::nullopt;
}

std::optional<Credentials> KeyringProvider::fetch_subprocess(
    std::string_view service_name,
    std::optional<std::string_view> username) {
    if (executable_ == "<dummy>") {
        return fetch_mock(service_name, username);
    }
    if (type_ != KeyringProviderType::Subprocess) {
        return std::nullopt;
    }

    std::vector<std::string> args;
    args.push_back("get");
    args.push_back(std::string(service_name));
    if (username.has_value()) {
        args.push_back(std::string(*username));
    } else {
        args.push_back("--mode");
        args.push_back("creds");
    }

    auto out = run_keyring_subprocess(executable_, args, timeout_);
    if (!out.spawned) {
        std::lock_guard<std::mutex> lk(mutex_);
        last_warning_ = "Failure running `keyring` command: " + out.diagnostic;
        return std::nullopt;
    }
    if (out.timed_out) {
        std::lock_guard<std::mutex> lk(mutex_);
        last_warning_ = out.diagnostic;
        return std::nullopt;
    }
    if (!out.success) {
        if (out.stderr_data.find("unrecognized arguments: --mode") != std::string::npos) {
            std::lock_guard<std::mutex> lk(mutex_);
            last_warning_ =
                "Attempted to fetch credentials using the `keyring` command, but it does not support `--mode creds`";
        }
        return std::nullopt;
    }

    const std::string& stdout_data = out.stdout_data;
    if (!is_valid_utf8(reinterpret_cast<const uint8_t*>(stdout_data.data()), stdout_data.size())) {
        std::lock_guard<std::mutex> lk(mutex_);
        last_warning_ = "Failed to parse response from `keyring` command";
        return std::nullopt;
    }

    std::string user_str;
    std::string pass_str;

    if (username.has_value()) {
        user_str = std::string(*username);
        pass_str = stdout_data;
        if (pass_str.size() >= 2 && pass_str.ends_with("\r\n")) {
            pass_str.resize(pass_str.size() - 2);
        } else if (!pass_str.empty() && pass_str.back() == '\n') {
            pass_str.pop_back();
        }
    } else {
        // Expecting two lines: username then password.
        std::size_t nl1 = stdout_data.find('\n');
        if (nl1 == std::string::npos) {
            return std::nullopt;
        }
        user_str = stdout_data.substr(0, nl1);
        if (!user_str.empty() && user_str.back() == '\r') user_str.pop_back();
        std::size_t pos2 = nl1 + 1;
        std::size_t nl2 = stdout_data.find('\n', pos2);
        pass_str = (nl2 == std::string::npos)
            ? stdout_data.substr(pos2)
            : stdout_data.substr(pos2, nl2 - pos2);
        if (!pass_str.empty() && pass_str.back() == '\r') pass_str.pop_back();
    }

    return Credentials{std::move(user_str), std::move(pass_str)};
}

std::optional<Credentials> KeyringProvider::fetch_service(
    std::string_view service_name,
    std::optional<std::string_view> username) {
    if (type_ == KeyringProviderType::Disabled && executable_ != "<dummy>") {
        return std::nullopt;
    }

    CacheKey key{std::string(service_name),
                 username.has_value() ? std::optional<std::string>(std::string(*username)) : std::nullopt};

    {
        std::lock_guard<std::mutex> lk(mutex_);
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            return it->second;
        }
    }

    std::optional<Credentials> result;
    if (executable_ == "<dummy>") {
        result = fetch_mock(service_name, username);
    } else {
        result = fetch_subprocess(service_name, username);
    }

    {
        std::lock_guard<std::mutex> lk(mutex_);
        cache_[std::move(key)] = result;
    }
    return result;
}

std::optional<Credentials> KeyringProvider::fetch(const DisplaySafeUrl& url,
                                                  std::optional<std::string_view> username) {
    // URLs without host or with embedded password are not looked up in keyring.
    if (!url.has_host()) {
        return std::nullopt;
    }
    if (url.password().has_value()) {
        return std::nullopt;
    }
    if (username.has_value() && username->empty()) {
        return std::nullopt;
    }

    // 1. Check the full URL first.
    auto full_url = url.as_str();
    auto creds = fetch_service(full_url, username);
    if (creds.has_value()) {
        return creds;
    }

    // 2. Fallback to host (or host:port if explicit port).
    std::string host = url.host();
    if (url.port().has_value()) {
        host += ":" + std::to_string(*url.port());
    }
    creds = fetch_service(host, username);
    if (creds.has_value()) {
        return creds;
    }

    // 3. For non-HTTPS URLs, try `scheme://host[:port]` to match stored scheme-qualified entries.
    if (url.scheme() != "https") {
        std::string scheme_host = url.scheme() + "://" + host;
        creds = fetch_service(scheme_host, username);
        if (creds.has_value()) {
            return creds;
        }
    }

    return std::nullopt;
}

std::optional<bool> KeyringProvider::store(const DisplaySafeUrl& url,
                                           const std::string& username,
                                           const std::string& password) {
    if (username.empty() || password.empty()) {
        return false;
    }
    // Subprocess keyring CLI provider does not support storing credentials.
    if (executable_ == "<dummy>") {
        auto clean = url.without_credentials();
        std::string target;
        if (clean.has_host() && !clean.path().empty()) {
            if (clean.scheme() != "https") {
                target += clean.scheme() + "://";
            }
            target += clean.host();
            if (clean.port().has_value()) {
                target += ":" + std::to_string(*clean.port());
            }
        } else {
            target = clean.to_raw_string();
        }
        mock_entries_.emplace_back(target, username, password);
        clear_cache();
        return true;
    }
    return std::nullopt;
}

bool KeyringProvider::remove(const DisplaySafeUrl& url, std::string_view username) {
    if (executable_ == "<dummy>") {
        auto clean = url.without_credentials();
        std::string target;
        if (clean.has_host() && !clean.path().empty()) {
            if (clean.scheme() != "https") {
                target += clean.scheme() + "://";
            }
            target += clean.host();
            if (clean.port().has_value()) {
                target += ":" + std::to_string(*clean.port());
            }
        } else {
            target = clean.to_raw_string();
        }
        auto it = std::remove_if(mock_entries_.begin(), mock_entries_.end(),
                                 [&](const auto& e) {
                                     return std::get<0>(e) == target && std::get<1>(e) == username;
                                 });
        bool erased = (it != mock_entries_.end());
        mock_entries_.erase(it, mock_entries_.end());
        clear_cache();
        return erased;
    }
    return false;
}

void KeyringProvider::clear_cache() {
    std::lock_guard<std::mutex> lk(mutex_);
    cache_.clear();
}

// ── Entry (in-memory credential entry parity with uv-keyring::Entry) ──────

namespace {
struct EntryRecord {
    std::vector<uint8_t> secret;
    bool has_secret = false;
};
std::mutex& entry_store_mutex() {
    static std::mutex m;
    return m;
}
std::unordered_map<std::string, EntryRecord>& entry_store() {
    static std::unordered_map<std::string, EntryRecord> store;
    return store;
}
std::string entry_key(const std::string& target, const std::string& service, const std::string& user) {
    return target + "\x1f" + service + "\x1f" + user;
}
} // namespace

Entry::Entry(std::string target, std::string service, std::string user)
    : target_(std::move(target)), service_(std::move(service)), user_(std::move(user)) {
    if (target_.empty()) {
        throw KeyringError(KeyringErrorKind::Invalid, "Attribute target is invalid: cannot be empty");
    }
    if (service_.size() > 255) {
        throw KeyringError(KeyringErrorKind::TooLong, "Attribute service is longer than platform limit");
    }
}

std::vector<uint8_t> Entry::get_secret() const {
    std::lock_guard<std::mutex> lk(entry_store_mutex());
    auto& store = entry_store();
    auto it = store.find(entry_key(target_, service_, user_));
    if (it == store.end() || !it->second.has_secret) {
        throw KeyringError(KeyringErrorKind::NoEntry, "No matching entry found in secure storage");
    }
    return it->second.secret;
}

std::string Entry::get_password() const {
    return decode_password(get_secret());
}

void Entry::set_secret(const std::vector<uint8_t>& secret) {
    std::lock_guard<std::mutex> lk(entry_store_mutex());
    auto& rec = entry_store()[entry_key(target_, service_, user_)];
    rec.secret = secret;
    rec.has_secret = true;
}

void Entry::set_password(const std::string& password) {
    set_secret(std::vector<uint8_t>(password.begin(), password.end()));
}

void Entry::delete_credential() {
    std::lock_guard<std::mutex> lk(entry_store_mutex());
    auto& store = entry_store();
    auto it = store.find(entry_key(target_, service_, user_));
    if (it == store.end() || !it->second.has_secret) {
        throw KeyringError(KeyringErrorKind::NoEntry, "No matching entry found in secure storage");
    }
    store.erase(it);
}

} // namespace yv::keyring
