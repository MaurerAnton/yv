#include "yv/unix.hpp"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sstream>
#include <stdexcept>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace yv::unix_util {

namespace {

std::atomic<bool> g_interrupted{false};
std::function<void()> g_ctrlc_callback;

extern "C" void ctrlc_signal_handler(int /*sig*/) {
    g_interrupted.store(true, std::memory_order_relaxed);
}

void close_fd(int& fd) {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

void write_errno_to_pipe(int fd, int err) {
    if (fd >= 0) {
        ssize_t ignored = ::write(fd, &err, sizeof(err));
        (void)ignored;
    }
}

int read_errno_from_pipe(int fd) {
    int err = 0;
    if (fd >= 0) {
        ssize_t n = ::read(fd, &err, sizeof(err));
        if (n != static_cast<ssize_t>(sizeof(err))) {
            return 0;
        }
    }
    return err;
}

bool set_nonblocking(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) return false;
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

} // anonymous namespace

// ============================================================
// RLIMIT_NOFILE
// ============================================================

std::string OpenFileLimitError::to_string() const {
    std::ostringstream out;
    switch (kind) {
        case Kind::GetLimitFailed:
            out << "failed to get open file limit: " << std::strerror(errno_code);
            break;
        case Kind::NegativeSoftLimit:
            out << "encountered unexpected negative soft limit";
            break;
        case Kind::AlreadySufficient:
            out << "soft limit (" << current << ") already meets the target (" << target << ")";
            break;
        case Kind::ExceedsHardLimit:
            out << "requested open file limit (" << target << ") exceeds the hard limit (" << hard << ")";
            break;
        case Kind::SetLimitFailed:
            out << "failed to set open file limit from " << current << " to " << target
                << ": " << std::strerror(errno_code);
            break;
    }
    return out.str();
}

OpenFileLimitOutcome adjust_open_file_limit() {
    struct rlimit rl {};
    if (::getrlimit(RLIMIT_NOFILE, &rl) != 0) {
        return OpenFileLimitError{OpenFileLimitError::Kind::GetLimitFailed, errno, 0, 0, 0};
    }

    uint64_t soft = static_cast<uint64_t>(rl.rlim_cur);
    uint64_t hard = static_cast<uint64_t>(rl.rlim_max);

    uint64_t target = std::min<uint64_t>(hard, MAX_NOFILE_LIMIT);
    if (soft >= target) {
        return OpenFileLimitError{OpenFileLimitError::Kind::AlreadySufficient, 0, soft, target, hard};
    }

    struct rlimit new_rl {};
    new_rl.rlim_cur = static_cast<rlim_t>(target);
    new_rl.rlim_max = rl.rlim_max;
    if (::setrlimit(RLIMIT_NOFILE, &new_rl) != 0) {
        return OpenFileLimitError{OpenFileLimitError::Kind::SetLimitFailed, errno, soft, target, hard};
    }
    return target;
}

OpenFileLimitOutcome set_open_file_limit(uint32_t limit) {
    struct rlimit rl {};
    if (::getrlimit(RLIMIT_NOFILE, &rl) != 0) {
        return OpenFileLimitError{OpenFileLimitError::Kind::GetLimitFailed, errno, 0, 0, 0};
    }

    uint64_t soft = static_cast<uint64_t>(rl.rlim_cur);
    uint64_t hard = static_cast<uint64_t>(rl.rlim_max);
    uint64_t target = static_cast<uint64_t>(limit);

    if (rl.rlim_max != RLIM_INFINITY && target > hard) {
        return OpenFileLimitError{OpenFileLimitError::Kind::ExceedsHardLimit, 0, soft, target, hard};
    }

    struct rlimit new_rl {};
    new_rl.rlim_cur = static_cast<rlim_t>(target);
    new_rl.rlim_max = rl.rlim_max;
    if (::setrlimit(RLIMIT_NOFILE, &new_rl) != 0) {
        return OpenFileLimitError{OpenFileLimitError::Kind::SetLimitFailed, errno, soft, target, hard};
    }
    return target;
}

OpenFileLimitOutcome adjust_nofile_limit() {
    return adjust_open_file_limit();
}

// ============================================================
// Сигналы
// ============================================================

void install_ctrlc_handler(std::function<void()> callback) {
    g_ctrlc_callback = std::move(callback);
    struct sigaction sa {};
    sa.sa_handler = ctrlc_signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    ::sigaction(SIGINT, &sa, nullptr);
    ::sigaction(SIGTERM, &sa, nullptr);
}

bool is_interrupted() {
    if (g_interrupted.load(std::memory_order_relaxed)) {
        return true;
    }
    return false;
}

void reset_interrupted() {
    g_interrupted.store(false, std::memory_order_relaxed);
}

// ============================================================
// Подпроцессы (pipe + fork + execvp + poll + waitpid)
// ============================================================

SubprocessResult run_subprocess(const std::vector<std::string>& argv,
                                const SubprocessOptions& opts) {
    if (argv.empty()) {
        throw std::invalid_argument("run_subprocess requires a non-empty argv vector");
    }

    SubprocessResult result;

    // Создаём каналы с O_CLOEXEC, чтобы не утекали в дочерние процессы.
    int stdin_pipe[2] = {-1, -1};
    int stdout_pipe[2] = {-1, -1};
    int stderr_pipe[2] = {-1, -1};
    int exec_err_pipe[2] = {-1, -1};

    const bool need_stdin_pipe = opts.stdin_data.has_value();
    const bool need_stdout_pipe = opts.capture_stdout || opts.merge_stderr;
    const bool need_stderr_pipe = opts.capture_stderr && !opts.merge_stderr;

    if (need_stdin_pipe && ::pipe(stdin_pipe) != 0) {
        result.exec_failed = true;
        result.error_message = std::string("pipe(stdin) failed: ") + std::strerror(errno);
        return result;
    }
    if (need_stdout_pipe && ::pipe(stdout_pipe) != 0) {
        close_fd(stdin_pipe[0]); close_fd(stdin_pipe[1]);
        result.exec_failed = true;
        result.error_message = std::string("pipe(stdout) failed: ") + std::strerror(errno);
        return result;
    }
    if (need_stderr_pipe && ::pipe(stderr_pipe) != 0) {
        close_fd(stdin_pipe[0]); close_fd(stdin_pipe[1]);
        close_fd(stdout_pipe[0]); close_fd(stdout_pipe[1]);
        result.exec_failed = true;
        result.error_message = std::string("pipe(stderr) failed: ") + std::strerror(errno);
        return result;
    }
    if (::pipe(exec_err_pipe) != 0) {
        close_fd(stdin_pipe[0]); close_fd(stdin_pipe[1]);
        close_fd(stdout_pipe[0]); close_fd(stdout_pipe[1]);
        close_fd(stderr_pipe[0]); close_fd(stderr_pipe[1]);
        result.exec_failed = true;
        result.error_message = std::string("pipe(exec_err) failed: ") + std::strerror(errno);
        return result;
    }

    // Устанавливаем FD_CLOEXEC для родительских концов.
    ::fcntl(exec_err_pipe[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(exec_err_pipe[1], F_SETFD, FD_CLOEXEC);

    // Подготовим аргументы до fork() с запасом по памяти.
    std::vector<char*> argv_ptrs;
    argv_ptrs.reserve(argv.size() + 1);
    for (const auto& a : argv) {
        argv_ptrs.push_back(const_cast<char*>(a.c_str()));
    }
    argv_ptrs.push_back(nullptr);

    const std::string cwd_str = opts.cwd.empty() ? std::string() : opts.cwd.string();

    pid_t pid = ::fork();
    if (pid < 0) {
        int err = errno;
        close_fd(stdin_pipe[0]); close_fd(stdin_pipe[1]);
        close_fd(stdout_pipe[0]); close_fd(stdout_pipe[1]);
        close_fd(stderr_pipe[0]); close_fd(stderr_pipe[1]);
        close_fd(exec_err_pipe[0]); close_fd(exec_err_pipe[1]);
        result.exec_failed = true;
        result.error_message = std::string("fork failed: ") + std::strerror(err);
        return result;
    }

    if (pid == 0) {
        // Дочерний процесс: только async-signal-safe действия.
        ::signal(SIGPIPE, SIG_DFL);
        ::signal(SIGINT, SIG_DFL);
        ::signal(SIGTERM, SIG_DFL);

        if (!cwd_str.empty()) {
            if (::chdir(cwd_str.c_str()) != 0) {
                write_errno_to_pipe(exec_err_pipe[1], errno);
                ::_exit(127);
            }
        }

        for (const auto& var : opts.env_remove) {
            ::unsetenv(var.c_str());
        }
        for (const auto& [k, v] : opts.env_set) {
            ::setenv(k.c_str(), v.c_str(), 1);
        }

        if (need_stdin_pipe) {
            ::dup2(stdin_pipe[0], STDIN_FILENO);
        }
        if (need_stdout_pipe) {
            ::dup2(stdout_pipe[1], STDOUT_FILENO);
        }
        if (opts.merge_stderr && need_stdout_pipe) {
            ::dup2(stdout_pipe[1], STDERR_FILENO);
        } else if (need_stderr_pipe) {
            ::dup2(stderr_pipe[1], STDERR_FILENO);
        }

        // Закрываем все каналы, чтобы не удерживать EOF.
        close_fd(stdin_pipe[0]); close_fd(stdin_pipe[1]);
        close_fd(stdout_pipe[0]); close_fd(stdout_pipe[1]);
        close_fd(stderr_pipe[0]); close_fd(stderr_pipe[1]);
        close_fd(exec_err_pipe[0]);

        ::execvp(argv_ptrs[0], argv_ptrs.data());
        write_errno_to_pipe(exec_err_pipe[1], errno);
        ::_exit(127);
    }

    // Родительский процесс
    close_fd(stdin_pipe[0]);
    close_fd(stdout_pipe[1]);
    close_fd(stderr_pipe[1]);
    close_fd(exec_err_pipe[1]);

    // Подготовим stdin для неблокирующей записи
    std::string stdin_buf = opts.stdin_data.value_or(std::string());
    std::size_t stdin_offset = 0;
    if (need_stdin_pipe) {
        if (stdin_buf.empty()) {
            close_fd(stdin_pipe[1]);
        } else {
            set_nonblocking(stdin_pipe[1]);
        }
    }

    if (stdout_pipe[0] >= 0) set_nonblocking(stdout_pipe[0]);
    if (stderr_pipe[0] >= 0) set_nonblocking(stderr_pipe[0]);

    const auto start_time = std::chrono::steady_clock::now();
    const auto deadline = opts.timeout_ms > 0
        ? start_time + std::chrono::milliseconds(opts.timeout_ms)
        : std::chrono::steady_clock::time_point::max();

    char read_buf[4096];

    while (stdout_pipe[0] >= 0 || stderr_pipe[0] >= 0 || stdin_pipe[1] >= 0) {
        // Проверка таймаута
        if (opts.timeout_ms > 0 && std::chrono::steady_clock::now() >= deadline) {
            result.timed_out = true;
            ::kill(pid, SIGTERM);
            // Дадим шанс завершиться корректно, затем SIGKILL
            auto kill_dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
            while (std::chrono::steady_clock::now() < kill_dl) {
                int st = 0;
                pid_t w = ::waitpid(pid, &st, WNOHANG);
                if (w == pid) {
                    pid = -1;
                    break;
                }
                ::usleep(10000);
            }
            if (pid > 0) {
                ::kill(pid, SIGKILL);
                int st = 0;
                ::waitpid(pid, &st, 0);
                pid = -1;
            }
            break;
        }

        struct pollfd fds[3];
        nfds_t nfds = 0;

        int idx_stdout = -1, idx_stderr = -1, idx_stdin = -1;
        if (stdout_pipe[0] >= 0) {
            idx_stdout = static_cast<int>(nfds);
            fds[nfds++] = {stdout_pipe[0], POLLIN, 0};
        }
        if (stderr_pipe[0] >= 0) {
            idx_stderr = static_cast<int>(nfds);
            fds[nfds++] = {stderr_pipe[0], POLLIN, 0};
        }
        if (stdin_pipe[1] >= 0) {
            idx_stdin = static_cast<int>(nfds);
            fds[nfds++] = {stdin_pipe[1], POLLOUT, 0};
        }
        if (nfds == 0) {
            break;
        }

        int poll_timeout = 50;
        if (opts.timeout_ms > 0) {
            auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            if (remaining <= 0) continue;
            poll_timeout = static_cast<int>(std::min<long long>(remaining, 50));
        }

        int pr = ::poll(fds, nfds, poll_timeout);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }

        if (idx_stdin >= 0 && (fds[idx_stdin].revents & (POLLOUT | POLLERR | POLLHUP))) {
            if (stdin_offset < stdin_buf.size()) {
                ssize_t n = ::write(stdin_pipe[1], stdin_buf.data() + stdin_offset, stdin_buf.size() - stdin_offset);
                if (n > 0) {
                    stdin_offset += static_cast<std::size_t>(n);
                } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                    close_fd(stdin_pipe[1]);
                }
            }
            if (stdin_offset >= stdin_buf.size()) {
                close_fd(stdin_pipe[1]);
            }
        }

        if (idx_stdout >= 0 && (fds[idx_stdout].revents & (POLLIN | POLLHUP | POLLERR))) {
            while (true) {
                ssize_t n = ::read(stdout_pipe[0], read_buf, sizeof(read_buf));
                if (n > 0) {
                    result.stdout_str.append(read_buf, static_cast<std::size_t>(n));
                } else if (n == 0) {
                    close_fd(stdout_pipe[0]);
                    break;
                } else {
                    if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                        close_fd(stdout_pipe[0]);
                    }
                    break;
                }
            }
        }

        if (idx_stderr >= 0 && (fds[idx_stderr].revents & (POLLIN | POLLHUP | POLLERR))) {
            while (true) {
                ssize_t n = ::read(stderr_pipe[0], read_buf, sizeof(read_buf));
                if (n > 0) {
                    result.stderr_str.append(read_buf, static_cast<std::size_t>(n));
                } else if (n == 0) {
                    close_fd(stderr_pipe[0]);
                    break;
                } else {
                    if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                        close_fd(stderr_pipe[0]);
                    }
                    break;
                }
            }
        }
    }

    close_fd(stdin_pipe[1]);
    close_fd(stdout_pipe[0]);
    close_fd(stderr_pipe[0]);

    // Проверяем ошибку execvp дочернего процесса
    int exec_err = read_errno_from_pipe(exec_err_pipe[0]);
    close_fd(exec_err_pipe[0]);
    if (exec_err != 0) {
        result.exec_failed = true;
        result.error_message = std::string("execvp failed: ") + std::strerror(exec_err);
    }

    if (pid > 0) {
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0) {
            if (errno != EINTR) {
                break;
            }
        }
        if (WIFEXITED(status)) {
            result.exit_code = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            result.signal = WTERMSIG(status);
            result.exit_code = -1;
        }
    }

    return result;
}

int exec_replace(const std::vector<std::string>& argv,
                 const SubprocessOptions& opts) {
    if (argv.empty()) {
        errno = EINVAL;
        return -1;
    }
    if (!opts.cwd.empty()) {
        if (::chdir(opts.cwd.c_str()) != 0) {
            return -1;
        }
    }
    for (const auto& var : opts.env_remove) {
        ::unsetenv(var.c_str());
    }
    for (const auto& [k, v] : opts.env_set) {
        ::setenv(k.c_str(), v.c_str(), 1);
    }

    std::vector<char*> argv_ptrs;
    argv_ptrs.reserve(argv.size() + 1);
    for (const auto& a : argv) {
        argv_ptrs.push_back(const_cast<char*>(a.c_str()));
    }
    argv_ptrs.push_back(nullptr);

    ::execvp(argv_ptrs[0], argv_ptrs.data());
    return -1;
}

} // namespace yv::unix_util
