#include "yv/console.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <termios.h>
#include <unistd.h>

namespace yv {

namespace {

std::atomic<int> g_color_choice{static_cast<int>(ColorChoice::Auto)};

std::optional<bool> is_stdlib_colors_enabled() {
    if (std::getenv("NO_COLOR")) return false;
    if (const char* f = std::getenv("FORCE_COLOR")) {
        if (f[0] == '\0' || std::string_view(f) == "1" || std::string_view(f) == "true") return true;
        if (std::string_view(f) == "0" || std::string_view(f) == "false") return false;
    }
    if (const char* cf = std::getenv("CLICOLOR_FORCE")) {
        if (cf[0] != '\0' && std::string_view(cf) != "0") return true;
    }
    if (const char* cl = std::getenv("CLICOLOR")) {
        if (cl[0] == '\0' || std::string_view(cl) == "0") return false;
    }
    return std::nullopt;
}

std::string read_response(std::string_view prompt) {
    std::cout << prompt;
    std::cout.flush();
    std::string line;
    std::getline(std::cin, line);
    while (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    return line;
}

std::string normalize_yes_no(std::string_view response) {
    std::string lower;
    lower.reserve(response.size());
    for (char c : response) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return lower;
}

} // anonymous namespace

// ============================================================
// Цвета и TTY
// ============================================================

void set_color_choice(ColorChoice choice) {
    g_color_choice.store(static_cast<int>(choice), std::memory_order_relaxed);
}

ColorChoice get_color_choice() {
    return static_cast<ColorChoice>(g_color_choice.load(std::memory_order_relaxed));
}

bool is_terminal_fd(int fd) {
    return ::isatty(fd) != 0;
}

bool stdin_is_terminal() { return is_terminal_fd(STDIN_FILENO); }
bool stdout_is_terminal() { return is_terminal_fd(STDOUT_FILENO); }
bool stderr_is_terminal() { return is_terminal_fd(STDERR_FILENO); }

ColorChoice resolve_color_choice(ColorChoice requested, bool is_tty) {
    if (requested == ColorChoice::Always) {
        return ColorChoice::Always;
    }
    if (requested == ColorChoice::Never) {
        return ColorChoice::Never;
    }
    // Auto: учитываем NO_COLOR / FORCE_COLOR / CLICOLOR, иначе isatty
    if (auto env = is_stdlib_colors_enabled()) {
        return *env ? ColorChoice::Always : ColorChoice::Never;
    }
    return is_tty ? ColorChoice::Always : ColorChoice::Never;
}

bool use_color_stdout() {
    return resolve_color_choice(get_color_choice(), stdout_is_terminal()) == ColorChoice::Always;
}

bool use_color_stderr() {
    return resolve_color_choice(get_color_choice(), stderr_is_terminal()) == ColorChoice::Always;
}

std::string strip_ansi(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    std::size_t i = 0;
    while (i < input.size()) {
        if (input[i] == '\x1b' && i + 1 < input.size() && input[i + 1] == '[') {
            i += 2;
            // CSI-последовательность заканчивается байтом 0x40..0x7E
            while (i < input.size()) {
                unsigned char c = static_cast<unsigned char>(input[i]);
                ++i;
                if (c >= 0x40 && c <= 0x7E) {
                    break;
                }
            }
            continue;
        }
        out.push_back(input[i]);
        ++i;
    }
    return out;
}

namespace {
std::string wrap_ansi(std::string_view s, const char* open, const char* close, bool color) {
    if (!color) return std::string(s);
    std::string out;
    out.reserve(s.size() + 12);
    out += open;
    out.append(s);
    out += close;
    return out;
}
} // anonymous namespace

std::string style_bold(std::string_view s, bool color) {
    return wrap_ansi(s, "\033[1m", "\033[0m", color);
}
std::string style_dim(std::string_view s, bool color) {
    return wrap_ansi(s, "\033[2m", "\033[0m", color);
}
std::string style_red(std::string_view s, bool color) {
    return wrap_ansi(s, "\033[31m", "\033[39m", color);
}
std::string style_green(std::string_view s, bool color) {
    return wrap_ansi(s, "\033[32m", "\033[39m", color);
}
std::string style_yellow(std::string_view s, bool color) {
    return wrap_ansi(s, "\033[33m", "\033[39m", color);
}
std::string style_blue(std::string_view s, bool color) {
    return wrap_ansi(s, "\033[34m", "\033[39m", color);
}
std::string style_cyan(std::string_view s, bool color) {
    return wrap_ansi(s, "\033[36m", "\033[39m", color);
}

// ============================================================
// Console
// ============================================================

Console::Console(ColorChoice choice) : choice_(choice) {}

bool Console::is_terminal() const {
    return stdout_is_terminal() || stderr_is_terminal();
}

bool Console::is_stdout_terminal() const { return stdout_is_terminal(); }
bool Console::is_stderr_terminal() const { return stderr_is_terminal(); }

bool Console::colors_enabled_stdout() const {
    return resolve_color_choice(choice_, stdout_is_terminal()) == ColorChoice::Always;
}

bool Console::colors_enabled_stderr() const {
    return resolve_color_choice(choice_, stderr_is_terminal()) == ColorChoice::Always;
}

void Console::print(std::string_view text, bool bold) {
    std::cout << (bold ? style_bold(text, colors_enabled_stdout()) : std::string(text)) << "\n";
}

void Console::eprint(std::string_view text) {
    std::cerr << text << "\n";
}

void Console::error(std::string_view text) {
    bool c = colors_enabled_stderr();
    std::cerr << style_red("error", c) << " " << style_bold(text, c) << "\n";
}

void Console::warning(std::string_view text) {
    bool c = colors_enabled_stderr();
    std::cerr << style_yellow("warning", c) << " " << style_bold(text, c) << "\n";
}

// ============================================================
// Интерактивные запросы
// ============================================================

bool confirm(std::string_view message, bool default_value) {
    std::string def_str = default_value ? "Y/n" : "y/N";
    std::string prompt = "? " + std::string(message) + " [" + def_str + "] > ";

    std::string response = read_response(prompt);
    if (response.empty()) {
        return default_value;
    }
    std::string norm = normalize_yes_no(response);
    if (norm == "y" || norm == "yes") return true;
    if (norm == "n" || norm == "no") return false;
    return default_value;
}

bool confirm_with_hint(std::string_view message, std::string_view hint, bool default_value) {
    std::cout << "hint: " << hint << "\n\n";
    return confirm(message, default_value);
}

std::string password(std::string_view prompt) {
    std::cout << prompt;
    std::cout.flush();

    bool restore_echo = false;
    struct termios old_term {};
    if (stdin_is_terminal()) {
        if (::tcgetattr(STDIN_FILENO, &old_term) == 0) {
            struct termios new_term = old_term;
            new_term.c_lflag &= ~static_cast<tcflag_t>(ECHO);
            if (::tcsetattr(STDIN_FILENO, TCSANOW, &new_term) == 0) {
                restore_echo = true;
            }
        }
    }

    std::string line;
    std::getline(std::cin, line);
    while (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }

    if (restore_echo) {
        ::tcsetattr(STDIN_FILENO, TCSANOW, &old_term);
    }
    std::cout << "\n";
    return line;
}

std::string username(std::string_view prompt) {
    return input(prompt);
}

std::string input(std::string_view prompt) {
    std::string line = read_response(prompt);
    return line;
}

// ============================================================
// human_readable_bytes (паритет с uv-console)
// ============================================================

std::pair<double, std::string_view> human_readable_bytes(uint64_t bytes) {
    static constexpr const char* UNITS[7] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    if (bytes < 1024) {
        return {static_cast<double>(bytes), UNITS[0]};
    }
    double quantity = static_cast<double>(bytes);
    std::size_t unit_idx = 0;
    for (std::size_t i = 1; i < 7; ++i) {
        if (1024.0 - quantity <= 0.0) {
            break;
        }
        quantity /= 1024.0;
        unit_idx = i;
    }
    return {quantity, UNITS[unit_idx]};
}

std::string format_human_readable_bytes(uint64_t bytes, int precision) {
    static constexpr const char* UNITS[7] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    if (bytes < 1024) {
        std::ostringstream out;
        out << bytes << "B";
        return out.str();
    }
    double rounding_margin = 0.0;
    if (precision >= 0) {
        rounding_margin = 0.5 / std::pow(10.0, static_cast<double>(precision));
    }
    double quantity = static_cast<double>(bytes);
    std::size_t unit_idx = 0;
    for (std::size_t i = 1; i < 7; ++i) {
        if (1024.0 - quantity > rounding_margin) {
            break;
        }
        quantity /= 1024.0;
        unit_idx = i;
    }
    std::ostringstream out;
    if (precision >= 0) {
        out << std::fixed << std::setprecision(precision) << quantity << UNITS[unit_idx];
    } else {
        // Компактный формат без лишних нулей после запятой (совместимость с Rust Display).
        out << std::setprecision(15) << quantity << UNITS[unit_idx];
    }
    return out.str();
}

} // namespace yv
