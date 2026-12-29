#include "yv/warnings.hpp"

#include <iostream>
#include <mutex>
#include <sstream>

namespace yv {

namespace {

std::mutex& warnings_mutex() {
    static std::mutex mtx;
    return mtx;
}

std::unordered_set<std::string>& warnings_set() {
    static std::unordered_set<std::string> set;
    return set;
}

void emit_warning_impl(const std::string& message) {
    std::cerr << "\033[1m\033[33mwarning\033[39m\033[0m\033[1m:\033[0m \033[1m"
              << message << "\033[0m" << std::endl;
}

std::string render_warning_chain(const std::exception& err, const Hints& hints) {
    // Приводим к Error для единого рендеринга, либо формируем простой Error с сообщением.
    if (const auto* yv_err = dynamic_cast<const Error*>(&err)) {
        ErrorOptions opts;
        opts.with_level("warning")
            .with_color("33")
            .with_nested_hints();
        return format_error_chain_with_options(*yv_err, hints, opts);
    }
    Error wrapper(err.what(), hints);
    ErrorOptions opts;
    opts.with_level("warning")
        .with_color("33")
        .with_nested_hints();
    return format_error_chain_with_options(wrapper, hints, opts);
}

} // anonymous namespace

void clear_warnings_deduplication() {
    std::lock_guard<std::mutex> lock(warnings_mutex());
    warnings_set().clear();
}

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

void write_warning_chain(const std::exception& err, const Hints& hints, std::ostream* out) {
    std::string rendered = render_warning_chain(err, hints);
    std::ostream& target = out ? *out : std::cerr;
    target << rendered;
    target.flush();
}

void write_warning_chain_once(const std::exception& err, const Hints& hints, std::ostream* out) {
    std::string rendered = render_warning_chain(err, hints);
    bool emit = false;
    {
        std::lock_guard<std::mutex> lock(warnings_mutex());
        emit = warnings_set().insert(rendered).second;
    }
    if (emit) {
        std::ostream& target = out ? *out : std::cerr;
        target << rendered;
        target.flush();
    }
}

void warn_user_with_chain(const std::exception& err, const Hints& hints) {
    if (WARNINGS_ENABLED.load(std::memory_order_relaxed)) {
        write_warning_chain(err, hints);
    }
}

void warn_user_once_with_chain(const std::exception& err, const Hints& hints) {
    if (WARNINGS_ENABLED.load(std::memory_order_relaxed)) {
        write_warning_chain_once(err, hints);
    }
}

std::string format_error_chain(
    const std::string& message,
    const std::vector<std::string>& sources,
    const std::string& level,
    const std::string& ansi_color)
{
    std::ostringstream out;
    out << "\033[" << ansi_color << ";1m" << level << "\033[0m\033[1m:\033[0m "
        << "\033[1m" << message << "\033[0m\n";

    for (const auto& source : sources) {
        std::istringstream lines(source);
        std::string line;
        bool first = true;
        const std::string padding = "  ";
        const std::string cause = "Caused by";
        const std::string child_padding(padding.size() + cause.size() + 2, ' ');

        while (std::getline(lines, line)) {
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
