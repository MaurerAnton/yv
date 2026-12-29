#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <source_location>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace yv::test_util {

// ============================================================
// Политика хранения временных директорий (паритет с uv-test)
// ============================================================

/// Поведение TempWorkspace при уничтожении.
enum class Retention {
    /// Всегда удалять директорию.
    Cleanup,
    /// Удалять только при успешном прохождении теста (без mark_failed()).
    RetainOnFailure,
    /// Всегда сохранять директорию для отладки.
    Keep,
};

/// Генерация уникального 64-битного идентификатора (PID + атомарный счётчик + время).
std::uint64_t next_unique_id();

// ============================================================
// Вспомогательные функции нормализации и редактирования
// ============================================================

/// Нормализовать имя пакета по PEP 503: нижний регистр, серии [-_.]+ заменяются на '-'.
std::string normalize_pypi_path(std::string_view name);

/// Опции нормализации вывода команд и снимков (snapshots).
struct NormalizeOptions {
    /// Удалять ANSI escape-последовательности (цвета, очистка строки).
    bool strip_ansi{true};
    /// Убирать пробелы и табуляции в конце каждой строки.
    bool trim_trailing_spaces{false};
    /// Гарантировать завершающий перевод строки (если вывод непустой).
    bool ensure_trailing_newline{false};
    /// Пути, подлежащие замене на стабильные маркеры (<ROOT>, <HOME>, <CACHE>, <VENV>).
    std::filesystem::path root_dir;
    std::filesystem::path home_dir;
    std::filesystem::path cache_dir;
    std::filesystem::path venv_dir;
};

/// Базовые нормализации: CRLF -> LF, удаление ANSI-последовательностей.
std::string normalize_output(std::string_view text);

/// Расширенная нормализация вывода с заменой временных путей и опциями форматирования.
std::string normalize_output(std::string_view text, const NormalizeOptions& opts);

/// Скрыть учётные данные (user:pass@ или token@) в URL для безопасных снимков.
std::string redact_url_credentials(std::string_view url);

// ============================================================
// Утверждения (assertions) для тестового каркаса
// ============================================================

/// Исключение, выбрасываемое при провале утверждения.
class AssertionError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

namespace detail {

template <typename T>
std::string format_value(const T& value) {
    if constexpr (std::is_same_v<std::decay_t<T>, bool>) {
        return value ? "true" : "false";
    } else if constexpr (std::is_convertible_v<const T&, std::string_view>) {
        return std::string(std::string_view(value));
    } else if constexpr (std::is_same_v<std::decay_t<T>, std::filesystem::path>) {
        return value.string();
    } else if constexpr (requires(std::ostringstream& os, const T& v) { os << v; }) {
        std::ostringstream oss;
        oss << value;
        return oss.str();
    } else {
        return "<unprintable>";
    }
}

std::string format_location(const std::source_location& loc);

} // namespace detail

void assert_true(bool condition, std::string_view message = {},
                 const std::source_location& loc = std::source_location::current());

void assert_false(bool condition, std::string_view message = {},
                  const std::source_location& loc = std::source_location::current());

/// Проверить наличие подстроки needle в haystack.
void assert_contains(std::string_view haystack, std::string_view needle,
                     std::string_view context = {},
                     const std::source_location& loc = std::source_location::current());

/// Проверить отсутствие подстроки needle в haystack.
void assert_not_contains(std::string_view haystack, std::string_view needle,
                         std::string_view context = {},
                         const std::source_location& loc = std::source_location::current());

/// Проверить равенство строк.
void assert_eq(std::string_view actual, std::string_view expected,
               std::string_view context = {},
               const std::source_location& loc = std::source_location::current());

/// Проверить неравенство строк.
void assert_ne(std::string_view actual, std::string_view not_expected,
               std::string_view context = {},
               const std::source_location& loc = std::source_location::current());

/// Шаблонная проверка равенства значений любого типа с поддержкой вывода в поток.
template <typename T, typename U>
void assert_eq(const T& actual, const U& expected, std::string_view context = {},
               const std::source_location& loc = std::source_location::current()) {
    if (!(actual == expected)) {
        std::ostringstream oss;
        oss << "assertion failed at " << detail::format_location(loc);
        if (!context.empty()) {
            oss << " [" << context << "]";
        }
        oss << ": expected `" << detail::format_value(expected) << "`, got `"
            << detail::format_value(actual) << "`";
        throw AssertionError(oss.str());
    }
}

/// Шаблонная проверка неравенства значений.
template <typename T, typename U>
void assert_ne(const T& actual, const U& not_expected, std::string_view context = {},
               const std::source_location& loc = std::source_location::current()) {
    if (actual == not_expected) {
        std::ostringstream oss;
        oss << "assertion failed at " << detail::format_location(loc);
        if (!context.empty()) {
            oss << " [" << context << "]";
        }
        oss << ": value must not equal `" << detail::format_value(actual) << "`";
        throw AssertionError(oss.str());
    }
}

// ============================================================
// Результат выполнения подпроцесса с замером длительности
// ============================================================

/// Расширенный результат запуска команды с замером времени выполнения.
struct CommandResult {
    int exit_code{-1};
    int signal{0};
    std::string stdout_str;
    std::string stderr_str;
    bool timed_out{false};
    bool exec_failed{false};
    std::chrono::milliseconds duration{0};

    bool ok() const noexcept {
        return !timed_out && !exec_failed && signal == 0 && exit_code == 0;
    }

    /// Объединённый вывод stdout + stderr (для проверок диагностики).
    std::string combined_output() const {
        std::string out = stdout_str;
        if (!stderr_str.empty()) {
            if (!out.empty() && out.back() != '\n') {
                out.push_back('\n');
            }
            out += stderr_str;
        }
        return out;
    }
};

// ============================================================
// RAII временное рабочее пространство TempWorkspace
// ============================================================

/// RAII-обёртка временного каталога с изолированными cache/venv/home и помощниками.
class TempWorkspace {
public:
    explicit TempWorkspace(std::string prefix = "yv-test-",
                           Retention retention = Retention::Cleanup);
    ~TempWorkspace();

    TempWorkspace(const TempWorkspace&) = delete;
    TempWorkspace& operator=(const TempWorkspace&) = delete;
    TempWorkspace(TempWorkspace&& other) noexcept;
    TempWorkspace& operator=(TempWorkspace&& other) noexcept;

    // --- Доступ к путям ---
    const std::filesystem::path& root() const noexcept { return root_; }
    std::filesystem::path path(const std::filesystem::path& rel) const;

    /// Создаёт и возвращает каталог кэша (<root>/cache).
    std::filesystem::path cache_dir() const;
    /// Создаёт и возвращает каталог виртуального окружения (<root>/venv).
    std::filesystem::path venv_dir() const;
    /// Создаёт и возвращает изолированный домашний каталог (<root>/home).
    std::filesystem::path home_dir() const;
    /// Создаёт и возвращает рабочий каталог проекта (<root>/workspace).
    std::filesystem::path workspace_dir() const;
    /// Создаёт и возвращает каталог бинарников (<root>/bin).
    std::filesystem::path bin_dir() const;
    /// Создаёт и возвращает каталог управляемых Python (<root>/python).
    std::filesystem::path python_dir() const;
    /// Создаёт и возвращает каталог состояния (<root>/state).
    std::filesystem::path state_dir() const;
    /// Создаёт и возвращает каталог архивов (<root>/archive).
    std::filesystem::path archive_dir() const;

    // --- Политика хранения и статус теста ---
    Retention retention() const noexcept { return retention_; }
    void set_retention(Retention r) noexcept { retention_ = r; }
    void mark_failed(bool failed = true) noexcept { failed_ = failed; }
    bool has_failed() const noexcept { return failed_; }

    // --- Файловые операции ---
    std::filesystem::path write_file(const std::filesystem::path& rel, std::string_view content);
    std::filesystem::path write_bytes(const std::filesystem::path& rel,
                                      const std::vector<std::uint8_t>& bytes);
    std::string read_file(const std::filesystem::path& rel) const;
    std::vector<std::uint8_t> read_bytes(const std::filesystem::path& rel) const;
    bool exists(const std::filesystem::path& rel) const;
    bool is_dir(const std::filesystem::path& rel) const;
    void make_dir(const std::filesystem::path& rel) const;
    bool remove(const std::filesystem::path& rel) const;

    // --- Генерация проектов PEP 621 ---
    /// Записать pyproject.toml с метаданными PEP 621 и опциональными dev-зависимостями.
    std::filesystem::path
    make_pyproject(const std::string& name, const std::string& version = "0.1.0",
                   const std::vector<std::string>& deps = {},
                   const std::vector<std::string>& dev_deps = {},
                   const std::string& requires_python = ">=3.8",
                   const std::filesystem::path& rel = "pyproject.toml");

    /// Создать минимальный src-layout пакет (pyproject.toml + src/<pkg>/__init__.py).
    std::filesystem::path
    make_package(const std::string& name, const std::string& version = "0.1.0",
                 const std::vector<std::string>& deps = {},
                 const std::vector<std::string>& dev_deps = {},
                 const std::string& requires_python = ">=3.8",
                 const std::filesystem::path& rel_dir = ".");

    // --- Запуск подпроцессов ---
    /// Запустить произвольную команду с изолированным окружением и замером времени.
    CommandResult run_command(const std::vector<std::string>& argv,
                              const std::vector<std::pair<std::string, std::string>>& env_overrides = {},
                              const std::filesystem::path& cwd = {}, int timeout_ms = 0,
                              bool merge_stderr = false) const;

    /// Запустить бинарник yv с изолированными HOME, YV_CACHE_DIR, UV_CACHE_DIR и др.
    CommandResult run_yv(const std::filesystem::path& yv_bin,
                         const std::vector<std::string>& args = {},
                         const std::vector<std::pair<std::string, std::string>>& env_overrides = {},
                         const std::filesystem::path& cwd = {}, int timeout_ms = 0,
                         bool merge_stderr = false) const;

    /// Нормализовать вывод с автоматической подстановкой путей данного workspace.
    std::string normalize(std::string_view text, NormalizeOptions extra = {}) const;

private:
    void cleanup() noexcept;

    std::filesystem::path root_;
    Retention retention_{Retention::Cleanup};
    bool failed_{false};
    bool owns_dir_{true};
};

// ============================================================
// Контекст теста TestContext (объединяет workspace и общие настройки)
// ============================================================

/// Высокоуровневый контекст теста: TempWorkspace + путь к бинарнику yv + общие env.
class TestContext {
public:
    explicit TestContext(std::string prefix = "yv-ctx-", Retention retention = Retention::Cleanup);

    TestContext(const TestContext&) = delete;
    TestContext& operator=(const TestContext&) = delete;

    TempWorkspace& workspace() noexcept { return workspace_; }
    const TempWorkspace& workspace() const noexcept { return workspace_; }

    const std::filesystem::path& root() const noexcept { return workspace_.root(); }
    std::filesystem::path path(const std::filesystem::path& rel) const { return workspace_.path(rel); }
    std::filesystem::path cache_dir() const { return workspace_.cache_dir(); }
    std::filesystem::path venv_dir() const { return workspace_.venv_dir(); }
    std::filesystem::path home_dir() const { return workspace_.home_dir(); }
    std::filesystem::path workspace_dir() const { return workspace_.workspace_dir(); }

    std::filesystem::path write_file(const std::filesystem::path& rel, std::string_view content) {
        return workspace_.write_file(rel, content);
    }
    std::filesystem::path write_bytes(const std::filesystem::path& rel,
                                      const std::vector<std::uint8_t>& bytes) {
        return workspace_.write_bytes(rel, bytes);
    }
    std::string read_file(const std::filesystem::path& rel) const {
        return workspace_.read_file(rel);
    }
    bool exists(const std::filesystem::path& rel) const { return workspace_.exists(rel); }

    std::filesystem::path
    make_pyproject(const std::string& name, const std::string& version = "0.1.0",
                   const std::vector<std::string>& deps = {},
                   const std::vector<std::string>& dev_deps = {},
                   const std::string& requires_python = ">=3.8",
                   const std::filesystem::path& rel = "pyproject.toml") {
        return workspace_.make_pyproject(name, version, deps, dev_deps, requires_python, rel);
    }

    std::filesystem::path
    make_package(const std::string& name, const std::string& version = "0.1.0",
                 const std::vector<std::string>& deps = {},
                 const std::vector<std::string>& dev_deps = {},
                 const std::string& requires_python = ">=3.8",
                 const std::filesystem::path& rel_dir = ".") {
        return workspace_.make_package(name, version, deps, dev_deps, requires_python, rel_dir);
    }

    /// Установить путь к тестируемому бинарнику yv.
    void set_yv_bin(std::filesystem::path bin) { yv_bin_ = std::move(bin); }
    const std::filesystem::path& yv_bin() const noexcept { return yv_bin_; }

    /// Добавить постоянную переопределённую переменную окружения для всех запусков.
    void set_env(std::string name, std::string value);
    const std::vector<std::pair<std::string, std::string>>& env() const noexcept { return env_; }

    CommandResult run_command(const std::vector<std::string>& argv,
                              const std::vector<std::pair<std::string, std::string>>& env_overrides = {},
                              const std::filesystem::path& cwd = {}, int timeout_ms = 0,
                              bool merge_stderr = false) const;

    CommandResult run_yv(const std::vector<std::string>& args = {},
                         const std::vector<std::pair<std::string, std::string>>& env_overrides = {},
                         const std::filesystem::path& cwd = {}, int timeout_ms = 0,
                         bool merge_stderr = false) const;

    void mark_failed(bool failed = true) noexcept { workspace_.mark_failed(failed); }
    bool has_failed() const noexcept { return workspace_.has_failed(); }

    std::string normalize(std::string_view text, NormalizeOptions extra = {}) const {
        return workspace_.normalize(text, extra);
    }

private:
    TempWorkspace workspace_;
    std::filesystem::path yv_bin_;
    std::vector<std::pair<std::string, std::string>> env_;
};

// ============================================================
// Функции обратной совместимости (существовали в заглушке yv-test)
// ============================================================

std::filesystem::path temp_dir();
bool create_test_package(const std::filesystem::path& dir, const std::string& name);

} // namespace yv::test_util

// Подключаем конструкторы пакетов и mock-сервер для удобства пользователей test_util.hpp.
#include "yv/mock_pypi.hpp"
#include "yv/wheel_builder.hpp"
