#include "yv/logging.hpp"
#include "yv/console.hpp"
#include "yv/static.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <spdlog/formatter.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>
#include <sstream>

namespace yv {

namespace {

class UvLogFormatter final : public spdlog::formatter {
public:
    explicit UvLogFormatter(UvFormat fmt) : fmt_(std::move(fmt)) {}

    void format(const spdlog::details::log_msg& msg, spdlog::memory_buf_t& dest) override {
        std::string ts;
        if (fmt_.display_timestamp) {
            auto now = std::chrono::system_clock::now();
            auto time_t_now = std::chrono::system_clock::to_time_t(now);
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                now.time_since_epoch()) % 1000;

            std::tm tm_buf{};
            localtime_r(&time_t_now, &tm_buf);

            char buf[40];
            std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
                          tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
                          tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec,
                          static_cast<int>(ms.count()));
            ts = buf;
        }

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

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string trim_ascii(std::string_view s) {
    std::size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    std::size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return std::string(s.substr(start, end - start));
}

} // anonymous namespace

// ============================================================
// UvFormat
// ============================================================

const char* UvFormat::level_color(int level) {
    using spdlog::level::level_enum;
    switch (static_cast<spdlog::level::level_enum>(level)) {
        case spdlog::level::trace:    return "\033[35m";
        case spdlog::level::debug:    return "\033[34m";
        case spdlog::level::info:     return "\033[32m";
        case spdlog::level::warn:     return "\033[33m";
        case spdlog::level::err:      return "\033[31m";
        case spdlog::level::critical: return "\033[31;1m";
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
        case spdlog::level::off:      return "OFF";
        default:                      return "UNKNOWN";
    }
}

std::string UvFormat::format(
    const std::string& /*logger_name*/,
    int level,
    const std::string& message,
    const std::string& timestamp_str) const {
    std::string cleaned = strip_ansi(message);
    std::ostringstream out;

    if (display_timestamp && !timestamp_str.empty()) {
        if (color_enabled) {
            out << "\033[2m" << timestamp_str << "\033[0m ";
        } else {
            out << timestamp_str << " ";
        }
    }

    if (display_level) {
        const char* color = level_color(level);
        const char* name = level_name(level);
        if (color_enabled && color[0] != '\0') {
            out << color << name << "\033[0m ";
        } else {
            out << name << " ";
        }
    }

    out << cleaned;
    return out.str();
}

void UvFormat::apply(std::shared_ptr<spdlog::logger> logger) const {
    logger->set_formatter(std::make_unique<UvLogFormatter>(*this));
}

void UvFormat::apply_to_sink(spdlog::sinks::sink& sink) const {
    sink.set_formatter(std::make_unique<UvLogFormatter>(*this));
}

// ============================================================
// Логгеры и уровни из окружения (паритет с uv-logging / uv/src/logging.rs)
// ============================================================

std::shared_ptr<spdlog::logger> create_uv_logger(
    const std::string& name,
    const UvFormat& format) {
    auto sink = std::make_shared<spdlog::sinks::stderr_color_sink_mt>();
    auto logger = std::make_shared<spdlog::logger>(name, sink);
    format.apply(logger);
    spdlog::register_logger(logger);
    return logger;
}

std::string parse_log_level_from_env(
    const std::string& rust_log,
    const std::string& yv_log) {
    // Приоритет: YV_LOG -> RUST_LOG -> UV_LOG -> "info".
    std::string directive;
    if (const char* env_yv = std::getenv("YV_LOG")) {
        directive = trim_ascii(env_yv);
    }
    if (directive.empty() && !yv_log.empty()) {
        directive = trim_ascii(yv_log);
    }
    if (directive.empty() && !rust_log.empty()) {
        directive = trim_ascii(rust_log);
    }
    if (directive.empty()) {
        if (const char* env_rust = std::getenv("RUST_LOG")) {
            directive = trim_ascii(env_rust);
        }
    }
    if (directive.empty()) {
        if (const char* env_uv = std::getenv("UV_LOG")) {
            directive = trim_ascii(env_uv);
        }
    }
    if (directive.empty()) {
        return "info";
    }

    // В RUST_LOG может быть список директив через запятую, например "warn,uv=debug"
    // Берём последний уровень или уровень для глобальной директивы.
    std::string chosen = "info";
    std::istringstream parts(directive);
    std::string part;
    while (std::getline(parts, part, ',')) {
        part = trim_ascii(part);
        if (part.empty()) continue;
        std::size_t eq = part.find('=');
        std::string level_tok = to_lower_ascii(eq == std::string::npos ? part : part.substr(eq + 1));
        if (level_tok == "off" || level_tok == "trace" || level_tok == "debug" ||
            level_tok == "info" || level_tok == "warn" || level_tok == "warning" ||
            level_tok == "error") {
            chosen = (level_tok == "warning") ? "warn" : level_tok;
        }
    }
    return chosen;
}

void init_uv_logging(bool display_timestamp, bool display_level, bool show_spans) {
    UvFormat fmt(display_timestamp, display_level, show_spans, use_color_stderr());
    auto logger = create_uv_logger("uv", fmt);
    spdlog::set_default_logger(logger);

    std::string level_str = parse_log_level_from_env("", "");
    if (level_str == "trace") spdlog::set_level(spdlog::level::trace);
    else if (level_str == "debug") spdlog::set_level(spdlog::level::debug);
    else if (level_str == "warn") spdlog::set_level(spdlog::level::warn);
    else if (level_str == "error") spdlog::set_level(spdlog::level::err);
    else if (level_str == "off") spdlog::set_level(spdlog::level::off);
    else spdlog::set_level(spdlog::level::info);
}

void init_uv_logging_with_level(std::string_view default_level,
                                bool display_timestamp,
                                bool color) {
    UvFormat fmt(display_timestamp, true, false, color);
    auto logger = create_uv_logger("uv", fmt);
    spdlog::set_default_logger(logger);

    std::string level_str = parse_log_level_from_env(std::string(default_level), "");
    if (level_str == "trace") spdlog::set_level(spdlog::level::trace);
    else if (level_str == "debug") spdlog::set_level(spdlog::level::debug);
    else if (level_str == "warn") spdlog::set_level(spdlog::level::warn);
    else if (level_str == "error") spdlog::set_level(spdlog::level::err);
    else if (level_str == "off") spdlog::set_level(spdlog::level::off);
    else spdlog::set_level(spdlog::level::info);
}

std::string format_uv_fields(std::string_view message) {
    return strip_ansi(message);
}

} // namespace yv
