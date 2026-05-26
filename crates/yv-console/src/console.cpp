#include "yv/console.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iostream>
#include <string>
#include <string_view>

namespace yv {

namespace {

/// Write a prompt to stdout and return a trimmed lowercase line from stdin.
std::string read_response(std::string_view prompt) {
    std::cout << prompt;
    std::cout.flush();
    std::string line;
    std::getline(std::cin, line);
    // Trim trailing carriage return (Windows-style)
    while (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    return line;
}

/// Check if a response is affirmative.
bool is_yes(std::string_view response) {
    // Strip leading/trailing whitespace and lowercase
    std::string lower;
    lower.reserve(response.size());
    for (char c : response) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return lower == "y" || lower == "yes";
}

/// Check if a response is negative.
bool is_no(std::string_view response) {
    std::string lower;
    lower.reserve(response.size());
    for (char c : response) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return lower == "n" || lower == "no";
}

} // anonymous namespace

bool confirm(std::string_view message, bool default_value) {
    // Build prompt
    std::string def_str = default_value ? "Y/n" : "y/N";
    std::string prompt = "? " + std::string(message) + " [" + def_str + "] > ";

    std::string response = read_response(prompt);

    if (response.empty()) {
        return default_value;
    }
    if (is_yes(response)) {
        return true;
    }
    if (is_no(response)) {
        return false;
    }
    // Default on unrecognized input
    return default_value;
}

bool confirm_with_hint(std::string_view message, std::string_view hint, bool default_value) {
    std::cout << "hint: " << hint << "\n\n";
    return confirm(message, default_value);
}

std::string password(std::string_view prompt) {
    // Simple stdin read - no terminal echo suppression in this basic version.
    // In production, use platform-specific terminal I/O (e.g., termios on Linux).
    std::cout << prompt;
    std::cout.flush();
    std::string line;
    std::getline(std::cin, line);
    while (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    std::cout << "\n";
    return line;
}

std::string username(std::string_view prompt) {
    return input(prompt);
}

std::string input(std::string_view prompt) {
    std::cout << prompt;
    std::cout.flush();
    std::string line;
    std::getline(std::cin, line);
    while (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    return line;
}

std::pair<double, std::string_view> human_readable_bytes(uint64_t bytes) {
    static constexpr std::string_view UNITS[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    constexpr std::size_t UNIT_COUNT = sizeof(UNITS) / sizeof(UNITS[0]);

    double bytes_f = static_cast<double>(bytes);
    if (bytes == 0) {
        return {0.0, UNITS[0]};
    }

    std::size_t i = static_cast<std::size_t>(std::log2(bytes_f) / 10.0);
    if (i >= UNIT_COUNT) {
        i = UNIT_COUNT - 1;
    }

    double val = bytes_f / std::pow(1024.0, static_cast<double>(i));
    return {val, UNITS[i]};
}

} // namespace yv
