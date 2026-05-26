#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_set>

namespace yv {

/// Global flag: whether user-facing warnings are enabled.
inline std::atomic<bool> WARNINGS_ENABLED{false};

/// Enable user-facing warnings.
inline void enable_warnings() {
    WARNINGS_ENABLED.store(true, std::memory_order_relaxed);
}

/// Disable user-facing warnings.
inline void disable_warnings() {
    WARNINGS_ENABLED.store(false, std::memory_order_relaxed);
}

/// Issue a user-facing warning (to stderr) if warnings are enabled.
/// The message is printed in bold with a yellow "warning:" prefix.
void warn_user(const std::string& message);

/// Issue a user-facing warning once (deduplicated by message content).
/// Uses a global mutex-protected set to track issued warnings.
void warn_user_once(const std::string& message);

/// Format an error chain to a writable stream.
/// level: e.g., "error" or "warning"
/// color: ANSI color code as a string (e.g., "31" for red, "33" for yellow).
/// Returns the formatted error chain as a string.
std::string format_error_chain(
    const std::string& message,
    const std::vector<std::string>& sources,
    const std::string& level,
    const std::string& ansi_color);

/// RAII helper to temporarily enable warnings in a scope.
class ScopedWarnings {
public:
    explicit ScopedWarnings(bool enable = true) : prev_(WARNINGS_ENABLED.exchange(enable, std::memory_order_relaxed)) {}
    ~ScopedWarnings() { WARNINGS_ENABLED.store(prev_, std::memory_order_relaxed); }
    ScopedWarnings(const ScopedWarnings&) = delete;
    ScopedWarnings& operator=(const ScopedWarnings&) = delete;
private:
    bool prev_;
};

} // namespace yv
