#pragma once

#include <memory>
#include <string>
#include <mutex>
#include <atomic>

// Forward-declare spdlog types
namespace spdlog {
class logger;
namespace sinks {
class sink;
}
}

namespace yv {

/// Custom logging formatter that mimics uv's tracing formatting.
/// Controls: display_timestamp, display_level, show_spans.
class UvFormat {
public:
    bool display_timestamp = false;
    bool display_level = true;
    bool show_spans = false;

    UvFormat() = default;

    /// Construct with all options.
    UvFormat(bool timestamp, bool level, bool spans)
        : display_timestamp(timestamp), display_level(level), show_spans(spans) {}

    /// Apply this format to a spdlog logger by installing a custom formatter.
    void apply(std::shared_ptr<spdlog::logger> logger) const;

    /// Install as a custom formatter on a sink.
    void apply_to_sink(spdlog::sinks::sink& sink) const;

    /// Format a log message according to the configured flags.
    /// Returns the formatted string (without trailing newline).
    std::string format(
        const std::string& logger_name,
        int level,
        const std::string& message,
        const std::string& timestamp_str) const;

private:
    /// Get ANSI color code for a log level.
    static const char* level_color(int level);

    /// Get level name string for a log level.
    static const char* level_name(int level);
};

/// Create a custom spdlog formatter and register it.
/// Returns a logger with UvFormat applied.
std::shared_ptr<spdlog::logger> create_uv_logger(
    const std::string& name,
    const UvFormat& format = UvFormat());

/// Initialize logging with the uv format defaults.
/// This sets up a default stderr logger.
void init_uv_logging(bool display_timestamp = false,
                     bool display_level = true,
                     bool show_spans = false);

} // namespace yv
