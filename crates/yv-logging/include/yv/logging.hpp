#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

// Предварительное объявление типов spdlog
namespace spdlog {
class logger;
namespace sinks {
class sink;
}
} // namespace spdlog

namespace yv {

/// Форматтер логов, повторяющий оформление tracing в uv (UvFormat).
class UvFormat {
public:
    bool display_timestamp = false;
    bool display_level = true;
    bool show_spans = false;
    bool color_enabled = false;

    UvFormat() = default;

    UvFormat(bool timestamp, bool level, bool spans, bool color = false)
        : display_timestamp(timestamp)
        , display_level(level)
        , show_spans(spans)
        , color_enabled(color) {}

    /// Применить формат к логгеру spdlog.
    void apply(std::shared_ptr<spdlog::logger> logger) const;

    /// Установить форматтер на sink.
    void apply_to_sink(spdlog::sinks::sink& sink) const;

    /// Отформатировать одну запись лога (без завершающего '\n').
    std::string format(
        const std::string& logger_name,
        int level,
        const std::string& message,
        const std::string& timestamp_str) const;

private:
    static const char* level_color(int level);
    static const char* level_name(int level);
};

/// Создать логгер spdlog с цветным stderr-синком (аналог uv_logging::uv_fields + UvFormat).
std::shared_ptr<spdlog::logger> create_uv_logger(
    const std::string& name,
    const UvFormat& format = UvFormat());

/// Разобрать директиву уровня логирования (RUST_LOG / YV_LOG / UV_LOG) в строку для spdlog.
/// Возвращает уровень spdlog (например "trace", "debug", "info", "warn", "error", "off").
std::string parse_log_level_from_env(
    const std::string& rust_log,
    const std::string& yv_log = "");

/// Инициализировать глобальное логирование по умолчанию.
void init_uv_logging(bool display_timestamp = false,
                     bool display_level = true,
                     bool show_spans = false);

/// Инициализировать логирование с явным уровнем и цветом (паритет с uv/src/logging.rs).
void init_uv_logging_with_level(std::string_view default_level,
                                bool display_timestamp = false,
                                bool color = true);

/// Отформатировать поля события UV-логирования (strip ANSI, key=value, аналог uv_fields).
std::string format_uv_fields(std::string_view message);

} // namespace yv
