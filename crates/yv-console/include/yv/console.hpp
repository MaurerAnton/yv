#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace yv {

/// Prompt the user for confirmation on stdin/stdout.
/// @param message The confirmation prompt message.
/// @param default_value The default response when the user presses Enter.
/// @returns true if the user confirms (y/yes), false otherwise (n/no).
bool confirm(std::string_view message, bool default_value = false);

/// Prompt the user for confirmation with an additional hint displayed before the prompt.
/// @param message The confirmation prompt message.
/// @param hint A hint string shown above the prompt.
/// @param default_value The default response when the user presses Enter.
/// @returns true if the user confirms, false otherwise.
bool confirm_with_hint(std::string_view message, std::string_view hint, bool default_value = false);

/// Prompt the user for a password (input is echoed back - for a simple implementation).
/// @param prompt The prompt string.
/// @returns The entered password.
std::string password(std::string_view prompt);

/// Prompt the user for a username.
/// @param prompt The prompt string.
/// @returns The entered username.
std::string username(std::string_view prompt);

/// Prompt the user for a line of input text.
/// @param prompt The prompt string.
/// @returns The entered text.
std::string input(std::string_view prompt);

/// Format a number of bytes into a human-readable SI-prefixed size (binary units).
/// @param bytes The number of bytes.
/// @returns A pair of (quantity, unit string like "KiB", "MiB", etc.).
std::pair<double, std::string_view> human_readable_bytes(uint64_t bytes);

} // namespace yv
