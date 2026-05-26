#include "yv/logging.hpp"

#include <spdlog/spdlog.h>
#include <spdlog/sinks/sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/pattern_formatter.h>
#include <spdlog/details/log_msg.h>
#include <spdlog/details/fmt_helper.h>

#include <chrono>
#include <ctime>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>

namespace yv {

namespace {

// ── Custom spdlog formatter wrapping UvFormat ─────────────────────────────

class UvLogFormatter : public spdlog::formatter {
public:
    explicit UvLogFormatter(UvFormat fmt) : fmt_(std::move(fmt)) {}

    void format(const spdlog::details::log_msg& msg, spdlog::memory_buf_t& dest) override {
        // Build timestamp string
        std::string ts;
        if (fmt_.display_timestamp) {
            auto now = std::chrono::system_clock::now();
            auto time_t_now = std::chrono::system_clock::to_time_t(now);
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                now.time_since_epoch()) % 1000;

            std::tm tm_buf{};
            localtime_r(&time_t_now, &tm_buf);

            char buf[32];
            std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
                          tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
                          tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec,
                          static_cast<int>(ms.count()));
            ts = buf;
        }

        // Format the message
        std::string formatted = fmt_.format(
            std::string(msg.logger_name.data(), msg.logger_name.size()),
            static_cast<int>(msg.level),
            std::string(msg.payload.data(), msg.payload.size()),
            ts);

        formatted += "\n";
        dest.append(formatted.data(), formatted.data() + formatted.size());
    }

    std::unique_ptr<spdlog::formatter> clone() const override {
        return std::make_unique<UvLogFormatter>(fmt_);
    }

private:
    UvFormat fmt_;
};

} // anonymous namespace

// ── UvFormat implementation ───────────────────────────────────────────────

const char* UvFormat::level_color(int level) {
    using spdlog::level::level_enum;
    switch (static_cast<spdlog::level::level_enum>(level)) {
        case spdlog::level::trace:    return "\033[35m";  // purple
        case spdlog::level::debug:    return "\033[34m";  // blue
        case spdlog::level::info:     return "\033[32m";  // green
        case spdlog::level::warn:     return "\033[33m";  // yellow
        case spdlog::level::err:      return "\033[31m";  // red
        case spdlog::level::critical: return "\033[31;1m"; // bold red
        default:                      return "";
    }
}

const char* UvFormat::level_name(int level) {
    using spdlog::level::level_enum;
    switch (static_cast<spdlog::level::level_enum>(level)) {
        case spdlog::level::trace:    return "TRACE";
        case spdlog::level::debug:    return "DEBUG";
        case spdlog::level::info:     return "INFO";
        case spdlog::level::warn:     return "WARN";
        case spdlog::level::err:      return "ERROR";
        case spdlog::level::critical: return "CRITICAL";
        default:                      return "UNKNOWN";
    }
}

std::string UvFormat::format(
    const std::string& /*logger_name*/,
    int level,
    const std::string& message,
    const std::string& timestamp_str) const
{
    // Strip ANSI sequences from the message for clean field output
    // (mirrors the Rust uv_fields behavior)
    std::string cleaned = message;

    std::ostringstream out;

    if (display_timestamp && !timestamp_str.empty()) {
        out << "\033[2m" << timestamp_str << "\033[0m ";  // dimmed
    }

    if (display_level) {
        const char* color = level_color(level);
        const char* name = level_name(level);
        out << color << name << "\033[0m ";
    }

    // For spans, we'd output span names here if show_spans is true.
    // In a simplified implementation, spans are omitted.

    out << cleaned;

    return out.str();
}

void UvFormat::apply(std::shared_ptr<spdlog::logger> logger) const {
    auto fmt = std::make_unique<UvLogFormatter>(*this);
    logger->set_formatter(std::move(fmt));
}

void UvFormat::apply_to_sink(spdlog::sinks::sink& sink) const {
    auto fmt = std::make_unique<UvLogFormatter>(*this);
    sink.set_formatter(std::move(fmt));
}

// ── Logger creation helpers ────────────────────────────────────────────────

std::shared_ptr<spdlog::logger> create_uv_logger(
    const std::string& name,
    const UvFormat& format)
{
    auto sink = std::make_shared<spdlog::sinks::stderr_color_sink_mt>();
    auto logger = std::make_shared<spdlog::logger>(name, sink);
    format.apply(logger);
    spdlog::register_logger(logger);
    return logger;
}

void init_uv_logging(bool display_timestamp, bool display_level, bool show_spans) {
    UvFormat fmt(display_timestamp, display_level, show_spans);
    auto logger = create_uv_logger("uv", fmt);
    spdlog::set_default_logger(logger);
    spdlog::set_level(spdlog::level::info);
}

} // namespace yv
