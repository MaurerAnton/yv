#include "yv/errors.hpp"
#include "yv/static.hpp"

#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <sys/ioctl.h>
#include <unistd.h>

namespace yv {

namespace {

constexpr const char HINT_PREFIX_CYAN[] = "\033[36m\033[1mhint\033[0m\033[39m\033[1m:\033[0m";
constexpr const char HINT_PREFIX_PLAIN[] = "hint:";

bool should_wrap_lines() {
    const char* val = std::getenv(yv::statics::EnvVars::UV_NO_WRAP.data());
    return val == nullptr;
}

std::optional<std::size_t> get_wrap_width(const std::optional<std::size_t>& width_override) {
    if (!should_wrap_lines()) {
        return std::nullopt;
    }
    if (width_override.has_value()) {
        return width_override;
    }
    if (const char* cols = std::getenv(yv::statics::EnvVars::COLUMNS.data())) {
        std::size_t parsed = 0;
        try {
            std::size_t idx = 0;
            std::string s(cols);
            parsed = std::stoul(s, &idx);
            if (idx == s.size() && parsed > 0) {
                return parsed;
            }
        } catch (...) {
        }
    }
    struct winsize ws {};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) {
        return static_cast<std::size_t>(ws.ws_col);
    }
    return std::nullopt;
}

/// Разбить строку на слова по ASCII-пробелам (без разбиения длинных слов).
std::vector<std::string> split_words_ascii(std::string_view line) {
    std::vector<std::string> words;
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && line[i] == ' ') ++i;
        if (i >= line.size()) break;
        std::size_t start = i;
        while (i < line.size() && line[i] != ' ') ++i;
        words.emplace_back(line.substr(start, i - start));
    }
    return words;
}

/// Разбить строку подсказки на слова, не разрывая фрагменты внутри обратных кавычек (`...`).
std::vector<std::string> split_words_hint(std::string_view line) {
    std::vector<std::string> words;
    std::size_t i = 0;
    while (i < line.size()) {
        bool in_code = false;
        std::size_t start = i;
        while (i < line.size()) {
            char c = line[i];
            if (c == '`') {
                in_code = !in_code;
            }
            ++i;
            if (c == ' ' && !in_code) {
                break;
            }
        }
        while (i < line.size() && line[i] == ' ') ++i;
        if (i > start) {
            std::string_view raw = line.substr(start, i - start);
            while (!raw.empty() && raw.back() == ' ') {
                raw.remove_suffix(1);
            }
            if (!raw.empty()) {
                words.emplace_back(raw);
            }
        }
    }
    return words;
}

std::string wrap_line(std::string_view line, std::size_t width, std::size_t indent,
                      bool preserve_backticks) {
    std::string indent_str(indent, ' ');
    auto words = preserve_backticks ? split_words_hint(line) : split_words_ascii(line);
    if (words.empty()) {
        return "";
    }

    if (width <= indent) {
        std::ostringstream out;
        for (std::size_t i = 0; i < words.size(); ++i) {
            if (i > 0) out << "\n";
            out << indent_str << words[i];
        }
        return out.str();
    }

    std::ostringstream out;
    std::string current_line = indent_str;
    for (const auto& word : words) {
        if (current_line.size() == indent_str.size()) {
            // Первое слово в строке (длинные слова не разбиваются)
            out << indent_str << word;
            current_line = indent_str + word;
        } else if (current_line.size() + 1 + word.size() <= width) {
            out << " " << word;
            current_line.push_back(' ');
            current_line += word;
        } else {
            out << "\n" << indent_str << word;
            current_line = indent_str + word;
        }
    }
    return out.str();
}

std::string wrap_text_impl(std::string_view text, std::optional<std::size_t> width,
                           std::size_t indent, bool preserve_backticks) {
    std::string indent_str(indent, ' ');
    std::ostringstream out;
    std::size_t pos = 0;
    bool first = true;
    while (pos <= text.size()) {
        std::size_t nl = text.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos)
            ? text.substr(pos)
            : text.substr(pos, nl - pos);
        if (!first) out << "\n";
        first = false;
        if (!line.empty()) {
            if (width.has_value()) {
                out << wrap_line(line, *width, indent, preserve_backticks);
            } else {
                out << indent_str << line;
            }
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
    return out.str();
}

std::string trim_ascii(std::string_view s) {
    std::size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    std::size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return std::string(s.substr(start, end - start));
}

} // anonymous namespace

// ============================================================
// Hints
// ============================================================

std::string Hints::to_string() const {
    std::ostringstream out;
    for (const auto& h : ordered()) {
        out << "\n" << HINT_PREFIX_CYAN << " " << h.message;
    }
    return out.str();
}

std::string ErrorWithHints::to_string() const {
    std::ostringstream out;
    out << error;
    if (!hints.empty()) {
        out << "\n" << hints.to_string();
    }
    return out.str();
}

std::string Diagnostic::to_string() const {
    std::ostringstream out;
    const char* color = (level == "error") ? "31" : "33";
    out << "\033[1m\033[" << color << "m" << level << "\033[39m\033[0m\033[1m:\033[0m " << message << "\n";
    for (const auto& cause : causes) {
        out << "  \033[1m\033[" << color << "mcause\033[39m\033[0m\033[1m:\033[0m " << cause << "\n";
    }
    for (const auto& h : hints.ordered()) {
        out << "  " << HINT_PREFIX_CYAN << " " << h.message << "\n";
    }
    return out.str();
}

// ============================================================
// ErrorChain
// ============================================================

void ErrorChain::write(const Error& err, std::ostream& out, std::string_view level) const {
    ErrorOptions opts;
    opts.level = std::string(level);
    opts.ansi_color = ansi_color;
    opts.nested_hints = true;
    write_error_chain_with_options(err, hints, opts, out);
}

std::string ErrorChain::format(const Error& err, std::string_view level) const {
    std::ostringstream out;
    write(err, out, level);
    return out.str();
}

// ============================================================
// Форматирование цепочек ошибок (паритет с uv-errors)
// ============================================================

std::string format_bytes(std::uint64_t bytes) {
    return std::to_string(bytes) + (bytes == 1 ? " byte" : " bytes");
}

void write_error_chain_with_options(const Error& err,
                                    const Hints& hints,
                                    const ErrorOptions& options,
                                    std::ostream& out) {
    const auto width = get_wrap_width(options.width_override);

    std::string main_msg = err.what();
    std::optional<std::size_t> main_wrap_width;
    if (width.has_value()) {
        main_wrap_width = *width;
    }
    std::string wrapped_main = wrap_text_impl(main_msg, main_wrap_width,
                                              options.level.size() + 2, false);
    wrapped_main = trim_ascii(wrapped_main);

    if (options.color_enabled) {
        out << "\033[1m\033[" << options.ansi_color << "m" << options.level
            << "\033[39m\033[0m\033[1m:\033[0m " << wrapped_main << "\n";
    } else {
        out << options.level << ": " << wrapped_main << "\n";
    }

    // Обход причин. std::exception::what() не хранит source, но Error может содержать
    // цепочку через dynamic_cast; для базового Error выводится только what(),
    // дополнительные причины передаются через Diagnostic.
    if (const auto* d = dynamic_cast<const Diagnostic*>(&err)) {
        for (const auto& cause : d->causes) {
            std::optional<std::size_t> cause_width;
            if (width.has_value()) {
                cause_width = *width > 9 ? (*width - 9) : 0;
            }
            std::string wrapped = wrap_text_impl(cause, cause_width, 0, false);
            std::istringstream lines(wrapped);
            std::string first;
            if (std::getline(lines, first)) {
                if (options.color_enabled) {
                    out << "  \033[1m\033[" << options.ansi_color << "mcause\033[39m\033[0m\033[1m:\033[0m "
                        << trim_ascii(first) << "\n";
                } else {
                    out << "  cause: " << trim_ascii(first) << "\n";
                }
                std::string extra;
                while (std::getline(lines, extra)) {
                    if (trim_ascii(extra).empty()) {
                        out << "\n";
                    } else {
                        out << "         " << extra << "\n";
                    }
                }
            }
        }
    }

    const Hints& effective_hints = hints.empty() ? err.hints() : hints;
    if (options.nested_hints) {
        for (const auto& h : effective_hints.ordered()) {
            std::optional<std::size_t> hw = h.wrap ? width : std::nullopt;
            std::string wrapped = wrap_text_impl(h.message, hw, 0, true);
            if (options.color_enabled) {
                out << "  " << HINT_PREFIX_CYAN << " " << trim_ascii(wrapped) << "\n";
            } else {
                out << "  hint: " << trim_ascii(wrapped) << "\n";
            }
        }
    } else if (!effective_hints.empty()) {
        if (options.color_enabled) {
            out << effective_hints.to_string() << "\n";
        } else {
            for (const auto& h : effective_hints.ordered()) {
                out << "\nhint: " << h.message;
            }
            out << "\n";
        }
    }
}

std::string format_error_chain_with_options(const Error& err,
                                            const Hints& hints,
                                            const ErrorOptions& options) {
    std::ostringstream out;
    write_error_chain_with_options(err, hints, options, out);
    return out.str();
}

void write_error_chain(const Error& err, const Hints& hints) {
    ErrorOptions opts;
    write_error_chain_with_options(err, hints, opts, std::cerr);
}

std::string debug_error_chain(const std::exception& err) {
    std::ostringstream out;
    out << "0: " << err.what();
    return out.str();
}

bool is_broken_pipe(const std::exception& err) {
    std::string msg = err.what();
    if (msg.find("Broken pipe") != std::string::npos ||
        msg.find("BrokenPipe") != std::string::npos ||
        msg.find("EPIPE") != std::string::npos) {
        return true;
    }
    return false;
}

bool is_broken_pipe_errno(int err_no) {
    return err_no == EPIPE;
}

} // namespace yv
