#include "yv/install_wheel/script.hpp"

#include "yv/fs.hpp"
#include "yv/pypi_types/direct_url.hpp"
#include "yv/trampoline_builder.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace yv::install {

// ============================================================================
// ScriptEntry
// ============================================================================

std::string ScriptEntry::import_name() const {
    auto dot = function.find('.');
    if (dot == std::string::npos) return function;
    return function.substr(0, dot);
}

namespace {

bool is_ident_char(char c) {
    unsigned char uc = static_cast<unsigned char>(c);
    return std::isalnum(uc) != 0 || c == '_' || c == '-' || c == '.';
}

bool is_space(char c) {
    return c == ' ' || c == '\t';
}

/// Разобрать значение entry point (упрощённый аналог astral regex из script.rs):
/// `module : function [extra1, extra2]`.
bool parse_entry_point_value(std::string_view value,
                             std::string& out_module,
                             std::string& out_function) {
    // Убрать ведущие/замыкающие пробелы
    while (!value.empty() && is_space(value.front())) value.remove_prefix(1);
    while (!value.empty() && is_space(value.back())) value.remove_suffix(1);
    if (value.empty()) return false;

    // Модуль до ':'
    size_t pos = 0;
    while (pos < value.size() && is_ident_char(value[pos])) ++pos;
    if (pos == 0) return false;
    out_module = std::string(value.substr(0, pos));

    while (pos < value.size() && is_space(value[pos])) ++pos;
    if (pos >= value.size() || value[pos] != ':') return false;
    ++pos;
    while (pos < value.size() && is_space(value[pos])) ++pos;

    // Функция до '[' или конца строки
    size_t func_start = pos;
    while (pos < value.size() && is_ident_char(value[pos])) ++pos;
    if (pos == func_start) return false;
    out_function = std::string(value.substr(func_start, pos - func_start));

    // Опциональная секция extras `[bar,baz]`
    while (pos < value.size() && is_space(value[pos])) ++pos;
    if (pos < value.size()) {
        if (value[pos] != '[') return false;
        ++pos;
        while (pos < value.size() && is_space(value[pos])) ++pos;
        bool has_extra_item = false;
        bool closed = false;
        while (pos < value.size()) {
            // Собрать элемент extra до запятой или ']'
            size_t item_start = pos;
            while (pos < value.size() && value[pos] != ',' && value[pos] != ']') ++pos;
            std::string_view item = value.substr(item_start, pos - item_start);
            while (!item.empty() && is_space(item.back())) item.remove_suffix(1);
            while (!item.empty() && is_space(item.front())) item.remove_prefix(1);
            for (char ch : item) {
                if (is_space(ch) || ch == '[') return false;
            }
            has_extra_item = has_extra_item || !item.empty();
            if (pos >= value.size()) return false; // незакрытая скобка
            if (value[pos] == ']') {
                ++pos;
                closed = true;
                break;
            }
            if (value[pos] == ',') {
                ++pos;
                while (pos < value.size() && is_space(value[pos])) ++pos;
            }
        }
        if (!closed || !has_extra_item) return false;
        while (pos < value.size() && is_space(value[pos])) ++pos;
        if (pos != value.size()) return false;
    }
    return true;
}

bool is_all_ascii_digits(std::string_view s) {
    if (s.empty()) return false;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

bool parse_u8_string(std::string_view s, uint8_t& out) {
    if (!is_all_ascii_digits(s)) return false;
    unsigned long val = 0;
    for (char c : s) {
        val = val * 10 + static_cast<unsigned long>(c - '0');
        if (val > 255) return false;
    }
    out = static_cast<uint8_t>(val);
    return true;
}

} // namespace

std::optional<ScriptEntry> ScriptEntry::from_value(std::string_view script_name,
                                                   std::string_view value) {
    if (!yv::pypi::EntryPoint::is_valid_script_name(script_name)) {
        return std::nullopt;
    }
    std::string mod;
    std::string func;
    if (!parse_entry_point_value(value, mod, func)) {
        return std::nullopt;
    }
    return ScriptEntry{std::string(script_name), std::move(mod), std::move(func)};
}

// ============================================================================
// EntryPoints: разбор entry_points.txt
// ============================================================================

std::vector<std::pair<ScriptEntry, bool>> EntryPoints::iter_all() const {
    std::vector<std::pair<ScriptEntry, bool>> out;
    out.reserve(console_scripts.size() + gui_scripts.size());
    for (const auto& s : console_scripts) out.emplace_back(s, false);
    for (const auto& s : gui_scripts) out.emplace_back(s, true);
    return out;
}

namespace {

/// Нормализовать переводы строк (LF / CRLF) и разбить на строки.
std::vector<std::string> split_ini_lines(std::string_view ini) {
    std::vector<std::string> lines;
    size_t i = 0;
    if (ini.size() >= 3 &&
        static_cast<unsigned char>(ini[0]) == 0xEF &&
        static_cast<unsigned char>(ini[1]) == 0xBB &&
        static_cast<unsigned char>(ini[2]) == 0xBF) {
        i = 3;
    }
    std::string cur;
    while (i < ini.size()) {
        char c = ini[i++];
        if (c == '\r') {
            // Одиночный CR обрабатывается как конец строки только в паре CRLF;
            // одиночный CR оставляет остаток строки невалидным разделителем секции.
            if (i < ini.size() && ini[i] == '\n') {
                ++i;
                lines.push_back(std::move(cur));
                cur.clear();
            } else {
                // Голый CR разрывает разбор заголовка/ключа в духе astral-ini
                lines.push_back(std::move(cur));
                cur.clear();
                lines.emplace_back("\x01");
            }
        } else if (c == '\n') {
            lines.push_back(std::move(cur));
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) lines.push_back(std::move(cur));
    return lines;
}

std::string trim_ascii(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && is_space(s[start])) ++start;
    size_t end = s.size();
    while (end > start && is_space(s[end - 1])) --end;
    return std::string(s.substr(start, end - start));
}

} // namespace

std::variant<EntryPoints, std::string> EntryPoints::parse(std::string_view ini, uint8_t python_minor) {
    auto lines = split_ini_lines(ini);
    std::string current_section;
    std::vector<std::pair<std::string, std::string>> raw_console;
    std::vector<std::pair<std::string, std::string>> raw_gui;

    for (const auto& line : lines) {
        if (line == "\x01") {
            // Голый CR внутри заголовка секции сбрасывает текущую секцию
            current_section.clear();
            continue;
        }
        std::string_view sv = line;
        while (!sv.empty() && is_space(sv.front())) sv.remove_prefix(1);
        while (!sv.empty() && is_space(sv.back())) sv.remove_suffix(1);
        if (sv.empty()) continue;
        // Комментарии `#` или `;`
        if (sv.front() == '#' || sv.front() == ';') continue;

        if (sv.front() == '[') {
            auto close = sv.find(']');
            if (close == std::string_view::npos) {
                return std::string("The wheel is invalid: `entry_points.txt` is invalid: unclosed section header");
            }
            // В заголовке секции не допускаются лишние символы (например `=` в `[example] = ...`)
            if (close + 1 < sv.size() && !std::all_of(sv.begin() + close + 1, sv.end(), is_space)) {
                // Допускаем трактовку как комментарий или нестандартную строку: astral-ini
                // в `[example] = pkg:main` закрывает секцию `[example]` до `=`.
                std::string_view rest = sv.substr(close + 1);
                while (!rest.empty() && is_space(rest.front())) rest.remove_prefix(1);
                if (!rest.empty() && rest.front() != '#' && rest.front() != ';') {
                    return std::string("The wheel is invalid: `entry_points.txt` is invalid: invalid section header");
                }
            }
            current_section = trim_ascii(sv.substr(1, close - 1));
            continue;
        }

        // В интересующих нас секциях допускается только разделитель `=`
        if (current_section == "console_scripts" || current_section == "gui_scripts") {
            auto eq = sv.find('=');
            auto colon = sv.find(':');
            // Если `=` нет, или перед ним встретилось `:` (например `script: package.module:main`),
            // считаем это синтаксической ошибкой INI / разделителя.
            if (eq == std::string_view::npos) {
                return std::string("The wheel is invalid: `entry_points.txt` is invalid: expected `=` delimiter");
            }
            if (colon != std::string_view::npos && colon < eq) {
                return std::string("The wheel is invalid: `entry_points.txt` is invalid: expected `=` delimiter");
            }
            std::string key = trim_ascii(sv.substr(0, eq));
            std::string val = trim_ascii(sv.substr(eq + 1));
            if (current_section == "console_scripts") {
                raw_console.emplace_back(std::move(key), std::move(val));
            } else {
                raw_gui.emplace_back(std::move(key), std::move(val));
            }
        }
    }

    // Проверка имён всех ключей до разбора callable и переписывания pip3
    for (const auto& section : {"console_scripts", "gui_scripts"}) {
        const auto& raw = std::string_view(section) == "console_scripts" ? raw_console : raw_gui;
        for (const auto& [name, _] : raw) {
            if (!yv::pypi::EntryPoint::is_valid_script_name(name)) {
                return std::string("The wheel is invalid: Invalid entry point name in [") +
                       section + "]: \"" + name + "\"";
            }
        }
    }

    auto convert_section = [](const std::vector<std::pair<std::string, std::string>>& raw)
        -> std::variant<std::vector<ScriptEntry>, std::string> {
        std::vector<ScriptEntry> result;
        result.reserve(raw.size());
        for (const auto& [name, value] : raw) {
            auto parsed = ScriptEntry::from_value(name, value);
            if (!parsed.has_value()) {
                return std::string("The wheel is invalid: invalid console script: `") + value + "`";
            }
            result.push_back(std::move(*parsed));
        }
        return result;
    };

    auto console_res = convert_section(raw_console);
    if (std::holds_alternative<std::string>(console_res)) {
        return std::get<std::string>(std::move(console_res));
    }
    auto gui_res = convert_section(raw_gui);
    if (std::holds_alternative<std::string>(gui_res)) {
        return std::get<std::string>(std::move(gui_res));
    }

    EntryPoints points;
    points.console_scripts = std::get<std::vector<ScriptEntry>>(std::move(console_res));
    points.gui_scripts = std::get<std::vector<ScriptEntry>>(std::move(gui_res));

    // Специальное правило uv (issue #1593): удалить старый пиповский `pip3.<digits>`
    points.console_scripts.erase(
        std::remove_if(points.console_scripts.begin(), points.console_scripts.end(),
                       [](const ScriptEntry& s) {
                           auto dot = s.name.find('.');
                           if (dot == std::string::npos) return false;
                           if (s.name.compare(0, 5, "pip3.") != 0) return false;
                           uint8_t dummy = 0;
                           return parse_u8_string(std::string_view(s.name).substr(dot + 1), dummy);
                       }),
        points.console_scripts.end());

    // И если есть `pip3`, добавить копию `pip3.<python_minor>`
    for (const auto& s : points.console_scripts) {
        if (s.name == "pip3") {
            ScriptEntry ver = s;
            ver.name = "pip3." + std::to_string(static_cast<unsigned>(python_minor));
            points.console_scripts.push_back(std::move(ver));
            break;
        }
    }

    return points;
}

std::variant<EntryPoints, std::string> EntryPoints::read(const fs::path& path, uint8_t python_minor) {
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        return EntryPoints{};
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::string("Failed to read `entry_points.txt`: " + path.string());
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    return parse(oss.str(), python_minor);
}

// ============================================================================
// Форматирование shebang и launcher-скриптов
// ============================================================================

std::string format_shell_shebang(const fs::path& executable, bool /*relocatable*/) {
    std::string exe_str = executable.string();
    return std::string(kShellShebang) + "'''exec' " + exe_str + " \"$0\" \"$@\"\n' '''";
}

std::string format_shebang(const fs::path& executable,
                           std::string_view os_name,
                           bool relocatable) {
    std::string exe_str = executable.string();
    if (os_name == "nt") {
        return "#!" + exe_str + "\r\n";
    }
    // Длина: `#!` + путь + `\n` (как в pip и uv-install-wheel/src/wheel.rs)
    const size_t shebang_length = 2 + exe_str.size() + 1;
    if (shebang_length > 127 || exe_str.find(' ') != std::string::npos || relocatable) {
        return format_shell_shebang(executable, relocatable);
    }
    return "#!" + exe_str + "\n";
}

fs::path get_script_executable(const fs::path& sys_executable, bool is_gui) {
#if defined(_WIN32)
    if (is_gui) {
        fs::path gui = sys_executable;
        std::string fname = gui.filename().string();
        if (fname == "python.exe") {
            gui.replace_filename("pythonw.exe");
            return gui;
        }
    }
#else
    (void)is_gui;
#endif
    return sys_executable;
}

std::string get_script_launcher(const ScriptEntry& entry_point, std::string_view shebang) {
    // Паритет с uv-install-wheel/src/wheel.rs::get_script_launcher
    std::string out;
    out.reserve(shebang.size() + 256);
    out.append(shebang);
    if (shebang.find("'''exec'") == std::string_view::npos) {
        out.push_back('\n');
    }
    out.append("# -*- coding: utf-8 -*-\n");
    out.append("import re\n");
    out.append("import sys\n");
    out.append("from ").append(entry_point.module).append(" import ").append(entry_point.function).append("\n");
    out.append("if __name__ == '__main__':\n");
    out.append("    sys.argv[0] = re.sub(r'(-script\\.pyw|\\.exe)?$', '', sys.argv[0])\n");
    out.append("    sys.exit(").append(entry_point.function).append("())\n");
    return out;
}

void write_script_launcher(const fs::path& bin_dir,
                           const ScriptEntry& entry,
                           const fs::path& python_executable,
                           std::string_view os_name,
                           bool is_gui,
                           bool relocatable) {
    fs::create_directories(bin_dir);
    fs::path launcher_executable = get_script_executable(python_executable, is_gui);
    std::string shebang = format_shebang(launcher_executable, os_name, relocatable);
    std::string python_script = get_script_launcher(entry, shebang);

    if (os_name == "nt") {
        auto built = yv::trampoline_builder::windows_script_launcher(
            python_script, is_gui, launcher_executable);
        if (std::holds_alternative<yv::trampoline_builder::BuilderError>(built)) {
            const auto& err = std::get<yv::trampoline_builder::BuilderError>(built);
            throw std::runtime_error("Failed to create Windows launcher for `" + entry.name +
                                     "`: " + err.to_string());
        }
        const auto& bytes = std::get<std::vector<uint8_t>>(built);
        fs::path out_path = bin_dir / (entry.name + ".exe");
        std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("Failed to write Windows launcher: " + out_path.string());
        }
        out.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) {
            throw std::runtime_error("Failed to flush Windows launcher: " + out_path.string());
        }
    } else {
        fs::path out_path = bin_dir / entry.name;
        std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("Failed to write launcher script: " + out_path.string());
        }
        out.write(python_script.data(), static_cast<std::streamsize>(python_script.size()));
        out.flush();
        if (!out) {
            throw std::runtime_error("Failed to flush launcher script: " + out_path.string());
        }
        // Права 0755 на POSIX
        std::error_code ec;
        fs::permissions(out_path,
                        fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                        fs::perms::others_read | fs::perms::others_exec,
                        fs::perm_options::replace, ec);
    }
}

bool remove_script_launcher(const fs::path& bin_dir,
                            std::string_view script_name,
                            std::string_view os_name) {
    bool removed = false;
    std::error_code ec;
    if (os_name == "nt") {
        for (const char* suffix : {".exe", ".exe.manifest", "-script.py"}) {
            fs::path p = bin_dir / (std::string(script_name) + suffix);
            if (fs::remove(p, ec)) removed = true;
        }
    } else {
        fs::path p = bin_dir / std::string(script_name);
        if (fs::remove(p, ec)) removed = true;
    }
    return removed;
}

bool reserved_script_name(std::string_view name) {
    static const std::unordered_set<std::string_view> kReserved = {
        "activate", "activate.bat", "activate.csh", "activate.fish", "activate.nu",
        "activate.ps1", "activate_this.py", "deactivate.bat", "pip", "pip3", "pip3.12",
        "pip3.13", "pip3.14", "pydoc", "pydoc3", "pydoc3.12", "pydoc3.13", "pydoc3.14",
        "python", "python3", "pythonw", "pythonw3"
    };
    if (kReserved.count(name) > 0) return true;
    if (name == "pv" || name == "uv") return true;
    // Зарезервированные имена `pythonX.Y` и `pythonwX.Y`
    auto match_ver = [](std::string_view s, std::string_view prefix) {
        if (!s.starts_with(prefix)) return false;
        s.remove_prefix(prefix.size());
        auto dot = s.find('.');
        if (dot == std::string_view::npos || dot == 0 || dot + 1 >= s.size()) return false;
        return is_all_ascii_digits(s.substr(0, dot)) && is_all_ascii_digits(s.substr(dot + 1));
    };
    return match_ver(name, "python") || match_ver(name, "pythonw") ||
           match_ver(name, "pydoc");
}

} // namespace yv::install
