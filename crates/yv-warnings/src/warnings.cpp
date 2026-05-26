#include "yv/warnings.hpp"

#include <iostream>
#include <sstream>
#include <mutex>

namespace yv {

namespace {

/// Deduplication set, protected by a mutex.
std::mutex& warnings_mutex() {
    static std::mutex mtx;
    return mtx;
}

std::unordered_set<std::string>& warnings_set() {
    static std::unordered_set<std::string> set;
    return set;
}

/// Internal: print a bold, yellow-prefixed warning to stderr (no color stripping here).
void emit_warning_impl(const std::string& message) {
    // ANSI escape codes for yellow bold "warning:" prefix, bold message
    std::cerr << "\033[1;33mwarning\033[0m\033[1m:\033[0m \033[1m" << message << "\033[0m" << std::endl;
}

} // anonymous namespace

void warn_user(const std::string& message) {
    if (WARNINGS_ENABLED.load(std::memory_order_relaxed)) {
        emit_warning_impl(message);
    }
}

void warn_user_once(const std::string& message) {
    if (!WARNINGS_ENABLED.load(std::memory_order_relaxed)) {
        return;
    }

    std::lock_guard<std::mutex> lock(warnings_mutex());
    if (warnings_set().insert(message).second) {
        emit_warning_impl(message);
    }
}

std::string format_error_chain(
    const std::string& message,
    const std::vector<std::string>& sources,
    const std::string& level,
    const std::string& ansi_color)
{
    std::ostringstream out;

    // Format the top-level message with color and bold.
    out << "\033[" << ansi_color << ";1m" << level << "\033[0m\033[1m:\033[0m "
        << "\033[1m" << message << "\033[0m\n";

    for (const auto& source : sources) {
        std::istringstream lines(source);
        std::string line;
        bool first = true;
        static const std::string padding = "  ";
        static const std::string cause = "Caused by";
        static const std::string child_padding(padding.size() + cause.size() + 2, ' ');

        while (std::getline(lines, line)) {
            // Trim trailing whitespace
            while (!line.empty() && (line.back() == ' ' || line.back() == '\r')) {
                line.pop_back();
            }

            if (first) {
                out << padding
                    << "\033[" << ansi_color << ";1m" << cause << "\033[0m: "
                    << line << "\n";
                first = false;
            } else if (line.empty()) {
                out << "\n";
            } else {
                out << child_padding << line << "\n";
            }
        }
    }

    return out.str();
}

} // namespace yv
