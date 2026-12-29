#pragma once

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace yv::unix_util {

// ============================================================
// Ограничения открытых файлов (RLIMIT_NOFILE) — паритет с uv-unix
// ============================================================

/// Максимальный запрашиваемый лимит открытых файлов (0x100000 = 1,048,576).
inline constexpr uint64_t MAX_NOFILE_LIMIT = 0x00100000ULL;

/// Ошибки изменения лимита открытых файлов (аналог OpenFileLimitError из uv-unix).
struct OpenFileLimitError {
    enum class Kind {
        GetLimitFailed,
        NegativeSoftLimit,
        AlreadySufficient,
        ExceedsHardLimit,
        SetLimitFailed,
    };

    Kind kind{Kind::GetLimitFailed};
    int errno_code{0};
    uint64_t current{0};
    uint64_t target{0};
    uint64_t hard{0};

    std::string to_string() const;
};

/// Результат изменения лимита: новый лимит или ошибка.
using OpenFileLimitOutcome = std::variant<uint64_t, OpenFileLimitError>;

/// Попытаться поднять мягкий лимит RLIMIT_NOFILE до min(hard_limit, 0x100000).
OpenFileLimitOutcome adjust_open_file_limit();

/// Установить конкретный мягкий лимит открытых файлов с сохранением жёсткого.
OpenFileLimitOutcome set_open_file_limit(uint32_t target);

/// Удобная обёртка поднятия RLIMIT_NOFILE (возвращает новый лимит или ошибку).
OpenFileLimitOutcome adjust_nofile_limit();

// ============================================================
// Обработка сигналов (Ctrl+C / SIGINT / SIGTERM)
// ============================================================

/// Установить обработчик SIGINT/SIGTERM; при получении сигнала выставляется is_interrupted() == true.
void install_ctrlc_handler(std::function<void()> callback = nullptr);

/// Проверить, был ли получен сигнал прерывания.
bool is_interrupted();

/// Сбросить флаг прерывания (для тестов / повторного запуска).
void reset_interrupted();

// ============================================================
// Безопасный запуск подпроцессов (ZERO std::system!)
// ============================================================

/// Опции запуска подпроцесса.
struct SubprocessOptions {
    /// Рабочая директория процесса (пустая = унаследовать текущую).
    std::filesystem::path cwd;

    /// Переменные окружения, которые нужно установить (имя, значение).
    std::vector<std::pair<std::string, std::string>> env_set;

    /// Переменные окружения, которые нужно удалить.
    std::vector<std::string> env_remove;

    /// Данные для передачи в stdin (если задано, stdin будет pipe).
    std::optional<std::string> stdin_data;

    /// Захватывать stdout (по умолчанию true).
    bool capture_stdout{true};

    /// Захватывать stderr (по умолчанию true).
    bool capture_stderr{true};

    /// Объединить stderr с stdout (перенаправить 2>&1 в pipe stdout).
    bool merge_stderr{false};

    /// Таймаут выполнения в миллисекундах (0 = без таймаута).
    int timeout_ms{0};
};

/// Псевдоним для совместимости с именованием RunOptions.
using RunOptions = SubprocessOptions;

/// Результат выполнения подпроцесса.
struct SubprocessResult {
    /// Код возврата (или -1, если процесс завершился по сигналу/таймауту).
    int exit_code{-1};

    /// Номер завершившего процесса сигнала (0, если не было сигнала).
    int signal{0};

    /// Захваченный вывод stdout.
    std::string stdout_str;

    /// Захваченный вывод stderr.
    std::string stderr_str;

    /// Был ли процесс прерван по таймауту.
    bool timed_out{false};

    /// Ошибка запуска (fork/pipe/execvp/signal).
    bool exec_failed{false};

    /// Дополнительное сообщение об ошибке запуска.
    std::string error_message;

    /// Успешное завершение с кодом 0 и без сигналов/таймаутов.
    bool ok() const noexcept {
        return !timed_out && !exec_failed && signal == 0 && exit_code == 0;
    }
};

/// Псевдоним результата для совместимости.
using SubprocessOutput = SubprocessResult;

/// Выполнить подпроцесс без шелл-интерполяции (pipe + fork + execvp + poll + waitpid).
/// Бросает std::invalid_argument, если argv пуст.
SubprocessResult run_subprocess(const std::vector<std::string>& argv,
                                const SubprocessOptions& opts = {});

/// Алиас run_subprocess (см. ARCHITECTURE_CONTRACTS.md).
inline SubprocessResult run_command(const std::vector<std::string>& argv,
                                    const SubprocessOptions& opts = {}) {
    return run_subprocess(argv, opts);
}

/// Заменить текущий процесс указанной программой через execvp (с применением cwd и env).
/// При ошибке возвращает -1 и заполняет errno.
int exec_replace(const std::vector<std::string>& argv,
                 const SubprocessOptions& opts = {});

} // namespace yv::unix_util
