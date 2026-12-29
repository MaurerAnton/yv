#pragma once

// yv-command-support: примитивы вывода, статусов завершения и диагностики,
// разделяемые между командами yv. Порт uv-command-support 0.14.0.
// Пространство имён: yv::command_support

#include "yv/console.hpp"
#include "yv/errors.hpp"
#include "yv/fs.hpp"
#include "yv/redacted.hpp"
#include "yv/shell.hpp"
#include "yv/static.hpp"
#include "yv/warnings.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::command_support {

// ============================================================================
// ExitStatus — код возврата команды (паритет с uv-command-support::ExitStatus)
// ============================================================================

struct ExitStatus {
    enum class Kind : std::uint8_t {
        Success = 0,
        Failure = 1,
        Error = 2,
        External = 3,
    };

    Kind kind{Kind::Success};
    std::uint8_t external_code{0};

    constexpr ExitStatus() = default;
    constexpr ExitStatus(Kind k, std::uint8_t ext = 0) : kind(k), external_code(ext) {}

    static constexpr ExitStatus success() noexcept { return {Kind::Success, 0}; }
    static constexpr ExitStatus failure() noexcept { return {Kind::Failure, 1}; }
    static constexpr ExitStatus error() noexcept { return {Kind::Error, 2}; }
    static constexpr ExitStatus external(std::uint8_t code) noexcept {
        return {Kind::External, code};
    }

    /// Константы совместимости с апстрим-именованием `ExitStatus::Success` и т.п.
    static const ExitStatus Success;
    static const ExitStatus Failure;
    static const ExitStatus Error;
    static ExitStatus External(std::uint8_t code);

    /// Код процесса POSIX (0/1/2 или код внешнего процесса).
    constexpr std::uint8_t exit_code() const noexcept {
        switch (kind) {
            case Kind::Success:
                return 0;
            case Kind::Failure:
                return 1;
            case Kind::Error:
                return 2;
            case Kind::External:
                return external_code;
        }
        return 1;
    }

    constexpr int code() const noexcept { return static_cast<int>(exit_code()); }
    constexpr bool is_success() const noexcept { return exit_code() == 0; }
    constexpr bool is_failure() const noexcept { return kind == Kind::Failure; }
    constexpr bool is_error() const noexcept { return kind == Kind::Error; }
    constexpr bool is_external() const noexcept { return kind == Kind::External; }

    std::string to_string() const;

    constexpr bool operator==(const ExitStatus& other) const noexcept = default;
};

inline constexpr ExitStatus ExitStatus::Success{ExitStatus::Kind::Success, 0};
inline constexpr ExitStatus ExitStatus::Failure{ExitStatus::Kind::Failure, 1};
inline constexpr ExitStatus ExitStatus::Error{ExitStatus::Kind::Error, 2};

// ============================================================================
// Форматирование длительности, размера и множественного числа
// ============================================================================

/// Форматировать длительность в стиле uv: `12ms`, `1.20s`, `2m 5s`, `1h 2m`.
std::string format_duration(std::chrono::milliseconds duration);

/// Форматировать размер в байтах в человекочитаемые единицы (B / KiB / MiB / ...).
std::string format_bytes(std::uint64_t bytes);

/// Склонение существительного по числу: `pluralize(1, "package", "packages") == "1 package"`,
/// `pluralize(2, "package", "packages") == "2 packages"`.
std::string pluralize(std::size_t count, std::string_view singular, std::string_view plural);

// ============================================================================
// Printer — структурированный вывод статусов команд (порт printer.rs)
// ============================================================================

enum class PrinterMode : std::uint8_t {
    Silent,
    Quiet,
    Default,
    Verbose,
    NoProgress,
};

class Printer {
public:
    explicit Printer(PrinterMode mode = PrinterMode::Default);

    /// Построить Printer из глобальных флагов CLI (`-q`, `-v`, `--no-progress`).
    static Printer from_settings(int quiet = 0, int verbose = 0, bool no_progress = false);

    PrinterMode mode() const noexcept { return mode_; }

    /// Подавляет ли прогресс-бар.
    bool suppresses_progress() const noexcept;

    /// Разрешён ли важный вывод в stdout (не подавляется в Quiet/Silent).
    bool stdout_important_enabled() const noexcept;
    bool stdout_enabled() const noexcept;
    bool stderr_important_enabled() const noexcept;
    bool stderr_enabled() const noexcept;

    // --- Форматирование и печать структурированных статусов (совместимо с uv) ---

    std::string format_resolved(std::size_t count,
                                std::chrono::milliseconds duration) const;
    std::string format_prepared(std::size_t count) const;
    std::string format_installed(std::size_t count) const;
    std::string format_uninstalled(std::size_t count) const;
    std::string format_audited(std::size_t count) const;
    std::string format_checked(std::size_t count) const;
    std::string format_added(std::size_t count) const;
    std::string format_removed(std::size_t count) const;

    std::string format_package_added(std::string_view name, std::string_view version) const;
    std::string format_package_removed(std::string_view name, std::string_view version) const;
    std::string format_package_reinstalled(std::string_view name, std::string_view version) const;
    std::string format_package_upgraded(std::string_view name,
                                        std::string_view from_version,
                                        std::string_view to_version) const;

    // --- Вывод в потоки (по умолчанию std::cout / std::cerr) ---

    void print_resolved(std::size_t count,
                        std::chrono::milliseconds duration,
                        std::ostream& out) const;
    void print_prepared(std::size_t count, std::ostream& out) const;
    void print_installed(std::size_t count, std::ostream& out) const;
    void print_uninstalled(std::size_t count, std::ostream& out) const;
    void print_audited(std::size_t count, std::ostream& out) const;

    void print_package_added(std::string_view name,
                             std::string_view version,
                             std::ostream& out) const;
    void print_package_removed(std::string_view name,
                               std::string_view version,
                               std::ostream& out) const;
    void print_package_reinstalled(std::string_view name,
                                   std::string_view version,
                                   std::ostream& out) const;

    void write_stdout(std::string_view text, std::ostream& out) const;
    void write_stdout_important(std::string_view text, std::ostream& out) const;
    void write_stderr(std::string_view text, std::ostream& err) const;
    void write_stderr_important(std::string_view text, std::ostream& err) const;
    void write_json(std::string_view json, std::ostream& out) const;

private:
    PrinterMode mode_{PrinterMode::Default};
};

// ============================================================================
// DiagnosticsReporter — вывод ошибок, подсказок и предупреждений
// ============================================================================

class DiagnosticsReporter {
public:
    explicit DiagnosticsReporter(yv::ColorChoice color = yv::ColorChoice::Auto,
                                 bool verbose = false);

    yv::ColorChoice color_choice() const noexcept { return color_; }
    bool verbose() const noexcept { return verbose_; }

    /// Отформатировать ошибку с подсказками (с опциональным ANSI-цветом).
    std::string format_error(const std::exception& err,
                             const yv::Hints& hints = yv::Hints::none()) const;
    std::string format_error(const yv::Error& err) const;

    /// Отформатировать диагностическое сообщение.
    std::string format_diagnostic(const yv::Diagnostic& diag) const;

    /// Напечатать ошибку и подсказки (обычно в stderr).
    void print_error(const std::exception& err,
                     const yv::Hints& hints = yv::Hints::none(),
                     std::ostream& err_stream = default_err_stream()) const;
    void print_error(const yv::Error& err, std::ostream& err_stream = default_err_stream()) const;

    /// Напечатать диагностическое сообщение.
    void print_diagnostic(const yv::Diagnostic& diag,
                          std::ostream& err_stream = default_err_stream()) const;

    /// Напечатать предупреждение (`warning: ...`).
    void print_warning(std::string_view message,
                       std::ostream& err_stream = default_err_stream()) const;

    /// Напечатать информационное сообщение (`info: ...`).
    void print_info(std::string_view message,
                    std::ostream& err_stream = default_err_stream()) const;

    /// Напечатать сообщение об успешном завершении.
    void print_success(std::string_view message, std::ostream& out = default_out_stream()) const;

    /// Преобразовать ExitStatus в системный код возврата процесса.
    static int exit_code(const ExitStatus& status) noexcept;

    /// Выбрать ExitStatus по типу ошибки (пользовательская -> Failure, иначе -> Error).
    static ExitStatus status_for_error(bool is_user_error) noexcept;

private:
    static std::ostream& default_out_stream();
    static std::ostream& default_err_stream();

    yv::ColorChoice color_{yv::ColorChoice::Auto};
    bool verbose_{false};
};

} // namespace yv::command_support
