#pragma once

#include <cstdint>
#include <iomanip>
#include <iosfwd>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace yv {

/// Выбор режима цветного вывода (аналог ColorChoice из uv/anstream).
enum class ColorChoice {
    Auto,
    Always,
    Never,
};

/// Установить глобальный режим вывода цвета.
void set_color_choice(ColorChoice choice);

/// Получить текущий глобальный режим вывода цвета.
ColorChoice get_color_choice();

/// Разрешить режим цвета с учётом NO_COLOR / FORCE_COLOR / CLICOLOR / CLICOLOR_FORCE / isatty.
ColorChoice resolve_color_choice(ColorChoice requested, bool is_tty);

/// Проверить, является ли fd терминалом (isatty).
bool is_terminal_fd(int fd);

/// Проверить, является ли stdin/stdout/stderr терминалом.
bool stdin_is_terminal();
bool stdout_is_terminal();
bool stderr_is_terminal();

/// Разрешён ли ANSI-цвет для stdout / stderr.
bool use_color_stdout();
bool use_color_stderr();

/// Удалить ANSI escape-последовательности из строки (аналог anstream::adapter::strip_str).
std::string strip_ansi(std::string_view input);

/// Обернуть строку ANSI-стилем, если цвета разрешены.
std::string style_bold(std::string_view s, bool color = true);
std::string style_dim(std::string_view s, bool color = true);
std::string style_red(std::string_view s, bool color = true);
std::string style_green(std::string_view s, bool color = true);
std::string style_yellow(std::string_view s, bool color = true);
std::string style_blue(std::string_view s, bool color = true);
std::string style_cyan(std::string_view s, bool color = true);

/// Запись в консоль (stdout/stderr) с соблюдением цветовых настроек (аналог uv-console).
class Console {
public:
    explicit Console(ColorChoice choice = ColorChoice::Auto);

    /// Вывести сообщение в stdout с переводом строки.
    void print(std::string_view text, bool bold = false);
    /// Вывести сообщение в stderr.
    void eprint(std::string_view text);
    /// Вывести строку ошибки.
    void error(std::string_view text);
    /// Вывести строку предупреждения.
    void warning(std::string_view text);
    /// Проверка TTY для stderr/stdout.
    bool is_terminal() const;
    bool is_stdout_terminal() const;
    bool is_stderr_terminal() const;
    ColorChoice color_choice() const { return choice_; }
    bool colors_enabled_stdout() const;
    bool colors_enabled_stderr() const;

private:
    ColorChoice choice_;
};

/// Запрос подтверждения пользователя в stdin/stdout.
bool confirm(std::string_view message, bool default_value = false);

/// Запрос подтверждения с подсказкой.
bool confirm_with_hint(std::string_view message, std::string_view hint, bool default_value = false);

/// Запрос пароля (с отключением эха на TTY через termios).
std::string password(std::string_view prompt);

/// Запрос имени пользователя.
std::string username(std::string_view prompt);

/// Запрос строки ввода.
std::string input(std::string_view prompt);

/// Форматировать размер в байтах в человекочитаемые IEC-единицы (B, KiB, MiB, GiB, TiB, PiB, EiB).
std::pair<double, std::string_view> human_readable_bytes(uint64_t bytes);

/// Форматировать размер в байтах с заданной точностью (паритет с uv-console human_readable_bytes).
std::string format_human_readable_bytes(uint64_t bytes, int precision = -1);

} // namespace yv
