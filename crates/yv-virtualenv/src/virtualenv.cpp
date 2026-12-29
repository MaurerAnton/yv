// yv-virtualenv: реализация создания PEP 405 виртуальных окружений (порт uv-virtualenv 0.14.0)
// Все вызовы Python выполняются только через yv::unix_util::run_subprocess (без внешнего шелла).

#include "yv/virtualenv.hpp"
#include "yv/virtualenv_templates.hpp"

#include "yv/console.hpp"
#include "yv/fs.hpp"
#include "yv/shell.hpp"
#include "yv/unix.hpp"
#include "yv/version.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <regex>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <variant>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace yv::virtualenv {

namespace fs = std::filesystem;

// ============================================================
// Обнаружение платформы
// ============================================================

Platform detect_platform() noexcept {
#if defined(_WIN32)
    return Platform::Windows;
#elif defined(__APPLE__)
    return Platform::MacOS;
#elif defined(__linux__)
    return Platform::Linux;
#else
    return Platform::Unknown;
#endif
}

const char* platform_bin_dir(Platform p) noexcept {
    return p == Platform::Windows ? "Scripts" : "bin";
}

const char* platform_lib_dir(Platform /*p*/) noexcept {
    return "lib";
}

const char* platform_python_exe(Platform p) noexcept {
    return p == Platform::Windows ? "python.exe" : "python3";
}

std::string_view exe_suffix(Platform p) noexcept {
    return p == Platform::Windows ? ".exe" : "";
}

// ============================================================
// VirtualenvError
// ============================================================

VirtualenvError VirtualenvError::io(std::string message) {
    return VirtualenvError(ErrorKind::Io, std::move(message));
}

VirtualenvError VirtualenvError::not_found(std::string interpreter) {
    return VirtualenvError(
        ErrorKind::NotFound,
        "Could not find a suitable Python executable for the virtual environment based on the interpreter: " +
            interpreter);
}

VirtualenvError VirtualenvError::python(std::string message) {
    return VirtualenvError(ErrorKind::Python, std::move(message));
}

VirtualenvError VirtualenvError::exists(std::string_view name, const fs::path& path) {
    std::string msg = "A " + std::string(name) + " already exists at: " +
                      fs_util::user_display(path);
    yv::Hints h;
    h.push("Use the `--clear` flag or set `UV_VENV_CLEAR=1` to replace the existing " +
           std::string(name));
    return VirtualenvError(ErrorKind::Exists, std::move(msg), std::string(name), path, std::move(h));
}

VirtualenvError VirtualenvError::clear_non_virtualenv(const fs::path& path) {
    yv::Hints h;
    h.push("Use the `--force` flag to remove the existing directory anyway");
    return VirtualenvError(ErrorKind::ClearNonVirtualenv,
                           "uv will not clear a directory that is not a virtual environment",
                           {}, path, std::move(h));
}

VirtualenvError VirtualenvError::non_utf8_path(const fs::path& path) {
    return VirtualenvError(ErrorKind::NonUtf8Path,
                           "Virtual environment path is not valid UTF-8: " +
                               fs_util::user_display(path),
                           {}, path);
}

// ============================================================
// Prompt
// ============================================================

Prompt Prompt::from_args(const std::optional<std::string>& prompt) {
    if (!prompt.has_value()) {
        return Prompt::none();
    }
    if (*prompt == ".") {
        return Prompt::current_directory_name();
    }
    return Prompt::static_text(*prompt);
}

std::optional<std::string> Prompt::resolve() const {
    switch (kind) {
        case Kind::CurrentDirectoryName: {
            const fs::path& cwd = fs_util::current_dir();
            if (!cwd.empty() && cwd.has_filename()) {
                return cwd.filename().string();
            }
            return std::nullopt;
        }
        case Kind::StaticText:
            return value;
        case Kind::None:
        default:
            return std::nullopt;
    }
}

// ============================================================
// RemovalReason и OnExisting
// ============================================================

std::string RemovalReason::to_string() const {
    switch (kind) {
        case Kind::UserRequest:
            return "requested with `--clear`";
        case Kind::ManagedEnvironment:
            return "environment is managed by uv";
        case Kind::TemporaryEnvironment:
            return "environment is temporary";
        default:
            return "";
    }
}

OnExisting OnExisting::from_args(bool allow_existing,
                                 bool clear,
                                 bool no_clear,
                                 ClearNonVirtualenv clear_non_virtualenv) {
    if (allow_existing) {
        return OnExisting::allow();
    }
    if (clear) {
        return OnExisting::remove(RemovalReason::user_request(clear_non_virtualenv));
    }
    if (no_clear) {
        return OnExisting::fail();
    }
    return OnExisting::prompt();
}

// ============================================================
// Вспомогательные утилиты
// ============================================================

namespace {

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

std::string to_lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

std::string normalize_key(std::string_view key) {
    std::string out;
    out.reserve(key.size());
    for (char c : key) {
        if (c == '_') {
            out.push_back('-');
        } else {
            out.push_back(c);
        }
    }
    return to_lower_ascii(out);
}

std::optional<bool> parse_bool_value(const std::string& value) {
    std::string lower = to_lower_ascii(trim_ascii(value));
    if (lower == "true" || lower == "1" || lower == "yes" || lower == "on") {
        return true;
    }
    if (lower == "false" || lower == "0" || lower == "no" || lower == "off") {
        return false;
    }
    return std::nullopt;
}

bool path_exists_lexical(const fs::path& p) {
    std::error_code ec;
    auto st = fs::symlink_status(p, ec);
    return !ec && st.type() != fs::file_type::not_found;
}

bool dir_is_empty(const fs::path& p) {
    std::error_code ec;
    auto it = fs::directory_iterator(p, ec);
    if (ec) {
        return false;
    }
    return it == fs::directory_iterator{};
}

void ensure_directory(const fs::path& p) {
    std::error_code ec;
    fs::create_directories(p, ec);
    if (ec) {
        throw VirtualenvError::io("Failed to create directory `" + p.string() + "`: " + ec.message());
    }
}

// Безопасная замена симлинка или копирование файла (аналог replace_symlink / symlink_or_copy).
void install_python_link_or_copy(const fs::path& target, const fs::path& link_path, bool prefer_symlinks) {
    std::error_code ec;
    if (path_exists_lexical(link_path)) {
        fs::remove(link_path, ec);
    }
    if (prefer_symlinks) {
        fs::create_symlink(target, link_path, ec);
        if (!ec) {
            return;
        }
        // Фоллбэк на копирование при отсутствии прав на симлинки (например, Windows без привилегий)
        ec.clear();
    }
    fs_util::copy_atomic_sync(target, link_path, &ec);
    if (ec) {
        throw VirtualenvError::io("Failed to copy Python executable `" + target.string() +
                                  "` to `" + link_path.string() + "`: " + ec.message());
    }
}

// Проверка наличия TTY для интерактивного подтверждения.
bool stderr_is_tty() noexcept {
#ifdef _WIN32
    return false;
#else
    return ::isatty(STDERR_FILENO) != 0;
#endif
}

// Запуск одноразового Python-скрипта для сбора метаданных интерпретатора.
struct ProbeResult {
    bool ok{false};
    std::string output;
    std::string error;
};

ProbeResult probe_python_interpreter(const std::string& exe_path) {
    static constexpr const char* PROBE_SCRIPT = R"PY(
import json, os, platform, site, sys, sysconfig

info = {
    "executable": os.path.abspath(sys.executable or ""),
    "base_executable": os.path.abspath(getattr(sys, "_base_executable", None) or sys.executable or ""),
    "version": "{}.{}.{}".format(sys.version_info.major, sys.version_info.minor, sys.version_info.micro),
    "version_info": "{}.{}.{}".format(sys.version_info.major, sys.version_info.minor, sys.version_info.micro),
    "python_minor_version": "{}.{}".format(sys.version_info.major, sys.version_info.minor),
    "major": sys.version_info.major,
    "minor": sys.version_info.minor,
    "prefix": sys.prefix,
    "exec_prefix": sys.exec_prefix,
    "base_prefix": sys.base_prefix,
    "base_exec_prefix": sys.base_exec_prefix,
    "implementation": getattr(sys.implementation, "name", "cpython"),
    "platform_python_implementation": platform.python_implementation(),
    "os_name": os.name,
    "sys_platform": sys.platform,
    "pointer_size": 8 if sys.maxsize > 2**32 else 4,
    "gil_disabled": bool(sysconfig.get_config_var("Py_GIL_DISABLED")),
    "is_standalone": bool(sysconfig.get_config_var("PYTHON_BUILD_STANDALONE")),
    "purelib": sysconfig.get_path("purelib") or "",
    "platlib": sysconfig.get_path("platlib") or "",
    "scripts": sysconfig.get_path("scripts") or "",
    "data": sysconfig.get_path("data") or "",
    "include": sysconfig.get_path("include") or "",
}
print(json.dumps(info))
)PY";

    yv::unix_util::SubprocessOptions opts;
    opts.capture_stdout = true;
    opts.capture_stderr = true;
    try {
        auto res = yv::unix_util::run_subprocess({exe_path, "-c", PROBE_SCRIPT}, opts);
        if (!res.ok()) {
            return ProbeResult{false, {}, "Python probe failed for `" + exe_path + "`: " + res.stderr_str};
        }
        return ProbeResult{true, res.stdout_str, {}};
    } catch (const std::exception& e) {
        return ProbeResult{false, {}, "Failed to run Python interpreter `" + exe_path + "`: " + e.what()};
    }
}

// Простой парсер JSON-объекта с плоскими парами ключ: значение (строка/число/bool).
// Изолирован от внешних зависимостей и устойчиво обрабатывает пробелы/экранирования.
struct FlatJsonFields {
    std::string str(const std::string& key, const std::string& def = "") const {
        auto it = strings_.find(key);
        return it != strings_.end() ? it->second : def;
    }
    int integer(const std::string& key, int def = 0) const {
        auto it = ints_.find(key);
        return it != ints_.end() ? it->second : def;
    }
    bool boolean(const std::string& key, bool def = false) const {
        auto it = bools_.find(key);
        return it != bools_.end() ? it->second : def;
    }

    static FlatJsonFields parse(std::string_view json) {
        FlatJsonFields out;
        std::size_t pos = json.find('{');
        if (pos == std::string_view::npos) return out;
        ++pos;
        while (pos < json.size()) {
            pos = json.find('"', pos);
            if (pos == std::string_view::npos) break;
            std::string key = read_json_string(json, pos);
            pos = json.find(':', pos);
            if (pos == std::string_view::npos) break;
            ++pos;
            while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n' || json[pos] == '\r')) {
                ++pos;
            }
            if (pos >= json.size()) break;
            if (json[pos] == '"') {
                out.strings_[key] = read_json_string(json, pos);
            } else if (json.compare(pos, 4, "true") == 0) {
                out.bools_[key] = true;
                pos += 4;
            } else if (json.compare(pos, 5, "false") == 0) {
                out.bools_[key] = false;
                pos += 5;
            } else if (json.compare(pos, 4, "null") == 0) {
                pos += 4;
            } else {
                std::size_t start = pos;
                while (pos < json.size() && ((json[pos] >= '0' && json[pos] <= '9') || json[pos] == '-')) {
                    ++pos;
                }
                if (pos > start) {
                    try {
                        out.ints_[key] = std::stoi(std::string(json.substr(start, pos - start)));
                    } catch (...) {
                    }
                }
            }
            pos = json.find(',', pos);
            if (pos == std::string_view::npos) break;
            ++pos;
        }
        return out;
    }

private:
    static std::string read_json_string(std::string_view json, std::size_t& pos) {
        // Пропуск открывающей кавычки
        if (pos < json.size() && json[pos] == '"') ++pos;
        std::string out;
        while (pos < json.size()) {
            char c = json[pos++];
            if (c == '"') break;
            if (c == '\\' && pos < json.size()) {
                char esc = json[pos++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'u': {
                        // Декодируем ASCII/UTF-8 BMP из \uXXXX (для наших путей достаточно ASCII)
                        if (pos + 4 <= json.size()) {
                            uint32_t cp = 0;
                            for (int i = 0; i < 4; ++i) {
                                char h = json[pos + i];
                                cp <<= 4;
                                if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
                                else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(h - 'A' + 10);
                            }
                            pos += 4;
                            if (cp < 0x80) {
                                out.push_back(static_cast<char>(cp));
                            } else if (cp < 0x800) {
                                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                            } else {
                                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                            }
                        }
                        break;
                    }
                    default:
                        out.push_back(esc);
                        break;
                }
            } else {
                out.push_back(c);
            }
        }
        return out;
    }

    std::unordered_map<std::string, std::string> strings_;
    std::unordered_map<std::string, int> ints_;
    std::unordered_map<std::string, bool> bools_;
};

} // namespace

// ============================================================
// PyVenvConfiguration
// ============================================================

PyVenvConfiguration PyVenvConfiguration::parse(std::string_view content) {
    PyVenvConfiguration cfg;
    std::size_t pos = 0;
    while (pos < content.size()) {
        std::size_t nl = content.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos)
                                    ? content.substr(pos)
                                    : content.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? content.size() : nl + 1;

        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        std::string trimmed = trim_ascii(line);
        if (trimmed.empty() || trimmed[0] == '#') {
            continue;
        }
        std::size_t eq = trimmed.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string key = normalize_key(trim_ascii(std::string_view(trimmed).substr(0, eq)));
        std::string val = trim_ascii(std::string_view(trimmed).substr(eq + 1));

        if (key == "home") {
            cfg.home = val;
        } else if (key == "implementation") {
            cfg.implementation = val;
        } else if (key == "uv") {
            cfg.uv = val;
        } else if (key == "yv") {
            cfg.yv = val;
        } else if (key == "version-info" || key == "version_info") {
            cfg.version_info = val;
        } else if (key == "python-version") {
            cfg.python_version = val;
        } else if (key == "include-system-site-packages") {
            if (auto b = parse_bool_value(val)) {
                cfg.include_system_site_packages = *b;
            }
        } else if (key == "relocatable") {
            if (auto b = parse_bool_value(val)) {
                cfg.relocatable = *b;
            }
        } else if (key == "seed") {
            if (auto b = parse_bool_value(val)) {
                cfg.seed = *b;
            }
        } else if (key == "prompt") {
            cfg.prompt = val;
        } else if (key == "base-prefix") {
            cfg.base_prefix = val;
        } else if (key == "base-exec-prefix") {
            cfg.base_exec_prefix = val;
        } else if (key == "base-executable") {
            cfg.base_executable = val;
        } else if (key == "venvlauncher-command" || key == "venvlauncher_command") {
            cfg.venvlauncher_command = val;
        } else {
            cfg.extra.emplace_back(std::move(key), std::move(val));
        }
    }
    return cfg;
}

std::optional<PyVenvConfiguration> PyVenvConfiguration::from_dir(const fs::path& venv_dir) {
    fs::path cfg_path = venv_dir / "pyvenv.cfg";
    std::ifstream ifs(cfg_path, std::ios::binary);
    if (!ifs.is_open()) {
        return std::nullopt;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return parse(ss.str());
}

std::string PyVenvConfiguration::to_string() const {
    std::ostringstream out;
    if (home.has_value()) {
        out << "home = " << *home << "\n";
    }
    if (implementation.has_value()) {
        out << "implementation = " << *implementation << "\n";
    }
    if (uv.has_value()) {
        out << "uv = " << *uv << "\n";
    }
    if (yv.has_value()) {
        out << "yv = " << *yv << "\n";
    }
    if (version_info.has_value()) {
        out << "version_info = " << *version_info << "\n";
    }
    if (python_version.has_value()) {
        out << "python-version = " << *python_version << "\n";
    }
    if (include_system_site_packages.has_value()) {
        out << "include-system-site-packages = "
            << (*include_system_site_packages ? "true" : "false") << "\n";
    }
    if (relocatable.has_value()) {
        out << "relocatable = " << (*relocatable ? "true" : "false") << "\n";
    }
    if (seed.has_value()) {
        out << "seed = " << (*seed ? "true" : "false") << "\n";
    }
    if (prompt.has_value()) {
        out << "prompt = " << *prompt << "\n";
    }
    if (base_prefix.has_value()) {
        out << "base-prefix = " << *base_prefix << "\n";
    }
    if (base_exec_prefix.has_value()) {
        out << "base-exec-prefix = " << *base_exec_prefix << "\n";
    }
    if (base_executable.has_value()) {
        out << "base-executable = " << *base_executable << "\n";
    }
    if (venvlauncher_command.has_value()) {
        out << "venvlauncher_command = " << *venvlauncher_command << "\n";
    }
    for (const auto& [k, v] : extra) {
        out << k << " = " << v << "\n";
    }
    return out.str();
}

void PyVenvConfiguration::write_to(const fs::path& pyvenv_cfg_path) const {
    std::string text = to_string();
    if (!fs_util::write_atomic_sync(pyvenv_cfg_path, text)) {
        throw VirtualenvError::io("Failed to write `" + pyvenv_cfg_path.string() + "`");
    }
}

std::optional<std::string> PyVenvConfiguration::get(std::string_view key) const {
    std::string k = normalize_key(key);
    if (k == "home") return home;
    if (k == "implementation") return implementation;
    if (k == "uv") return uv;
    if (k == "yv") return yv;
    if (k == "version-info" || k == "version_info") return version_info;
    if (k == "python-version") return python_version;
    if (k == "include-system-site-packages" && include_system_site_packages.has_value()) {
        return *include_system_site_packages ? "true" : "false";
    }
    if (k == "relocatable" && relocatable.has_value()) {
        return *relocatable ? "true" : "false";
    }
    if (k == "seed" && seed.has_value()) {
        return *seed ? "true" : "false";
    }
    if (k == "prompt") return prompt;
    if (k == "base-prefix") return base_prefix;
    if (k == "base-exec-prefix") return base_exec_prefix;
    if (k == "base-executable") return base_executable;
    if (k == "venvlauncher-command" || k == "venvlauncher_command") return venvlauncher_command;
    for (const auto& [ek, ev] : extra) {
        if (normalize_key(ek) == k) {
            return ev;
        }
    }
    return std::nullopt;
}

// ============================================================
// VirtualEnvironment
// ============================================================

VirtualEnvironment::VirtualEnvironment(fs::path root,
                                       fs::path executable,
                                       fs::path base_executable,
                                       VenvScheme scheme)
    : root_(std::move(root))
    , executable_(std::move(executable))
    , base_executable_(std::move(base_executable))
    , scheme_(std::move(scheme)) {}

fs::path VirtualEnvironment::scripts() const {
    if (!scheme_.scripts.empty()) {
        return scheme_.scripts;
    }
    return root_ / platform_bin_dir(detect_platform());
}

fs::path VirtualEnvironment::site_packages() const {
    if (!scheme_.purelib.empty()) {
        return scheme_.purelib;
    }
    return root_ / "lib" / "python3" / "site-packages";
}

fs::path VirtualEnvironment::pyvenv_cfg() const {
    return root_ / "pyvenv.cfg";
}

std::optional<PyVenvConfiguration> VirtualEnvironment::read_pyvenv_cfg() const {
    return PyVenvConfiguration::from_dir(root_);
}

// ============================================================
// Определение интерпретатора Python
// ============================================================

PythonInfo discover_python(std::string_view explicit_path) {
    std::vector<fs::path> candidates;
    auto add_candidate = [&](const fs::path& p) {
        if (p.empty()) return;
        for (const auto& existing : candidates) {
            if (existing == p) return;
        }
        candidates.push_back(p);
    };

    if (!explicit_path.empty()) {
        std::string ep(explicit_path);
        // Если передано имя команды (без разделителей пути), ищем через which()
        if (ep.find('/') == std::string::npos && ep.find('\\') == std::string::npos) {
            if (auto found = fs_util::which(ep)) {
                add_candidate(*found);
            } else {
                add_candidate(fs::path(ep));
            }
        } else {
            add_candidate(fs::path(ep));
        }
    }

    // Проверка VIRTUAL_ENV (если задано — предпочитаем интерпретатор активного окружения)
    if (const char* venv_env = std::getenv("VIRTUAL_ENV"); venv_env && venv_env[0] != '\0') {
        add_candidate(fs::path(venv_env) / platform_bin_dir(detect_platform()) / platform_python_exe(detect_platform()));
    }

    // Стандартные имена в PATH
    if (auto p3 = fs_util::which("python3")) add_candidate(*p3);
    if (auto p = fs_util::which("python")) add_candidate(*p);

    // Попытка подключить python3.X из PATH, если python3 не найден
    if (candidates.empty()) {
        for (int minor = 14; minor >= 8; --minor) {
            std::string name = "python3." + std::to_string(minor);
            if (auto px = fs_util::which(name)) {
                add_candidate(*px);
                break;
            }
        }
    }

    if (candidates.empty()) {
        throw VirtualenvError::not_found(explicit_path.empty() ? "python3" : std::string(explicit_path));
    }

    std::string last_error;
    for (const fs::path& candidate : candidates) {
        std::error_code ec;
        if (!fs::exists(candidate, ec) && candidate.has_parent_path()) {
            last_error = "Python interpreter not found at `" + candidate.string() + "`";
            continue;
        }
        ProbeResult probe = probe_python_interpreter(candidate.string());
        if (probe.ok) {
            FlatJsonFields jf = FlatJsonFields::parse(probe.output);
            PythonInfo info;
            info.executable = jf.str("executable", candidate.string());
            info.base_executable = jf.str("base_executable", info.executable);
            info.version = jf.str("version", "3.0.0");
            info.version_major = std::to_string(jf.integer("major", 3));
            info.version_minor = std::to_string(jf.integer("minor", 0));
            info.version_major_int = jf.integer("major", 3);
            info.version_minor_int = jf.integer("minor", 0);
            info.prefix = jf.str("prefix");
            info.exec_prefix = jf.str("exec_prefix", info.prefix);
            info.base_prefix = jf.str("base_prefix", info.prefix);
            info.base_exec_prefix = jf.str("base_exec_prefix", info.exec_prefix);
            info.libdir = jf.str("purelib");
            info.platlib = jf.str("platlib", info.libdir);
            info.scripts_dir = platform_bin_dir(detect_platform());
            info.site_packages = "lib/python" + info.version_major + "." + info.version_minor + "/site-packages";
            info.implementation = jf.str("implementation", "cpython");
            info.platform_python_implementation =
                jf.str("platform_python_implementation", "CPython");
            info.os_name = jf.str("os_name", "posix");
            info.sys_platform = jf.str("sys_platform", "linux");
            info.pointer_size = jf.integer("pointer_size", 8);
            info.gil_disabled = jf.boolean("gil_disabled", false);
            info.is_standalone = jf.boolean("is_standalone", false);
            return info;
        }
        last_error = probe.error;
    }

    throw VirtualenvError::not_found(last_error.empty() ? std::string(explicit_path) : last_error);
}

// ============================================================
// Рендеринг шаблонов и вспомогательные функции активации
// ============================================================

std::string render_template(std::string_view tmpl,
                            const std::vector<std::pair<std::string, std::string>>& replacements) {
    static const std::regex placeholder_re(R"RE(\{\{ ([A-Z0-9_]+) \}\})RE");
    std::string input(tmpl);
    std::string output;
    output.reserve(input.size());

    auto begin = std::sregex_iterator(input.begin(), input.end(), placeholder_re);
    auto end = std::sregex_iterator();
    std::size_t last_pos = 0;

    for (auto it = begin; it != end; ++it) {
        const std::smatch& match = *it;
        std::size_t match_pos = static_cast<std::size_t>(match.position());
        std::size_t match_len = static_cast<std::size_t>(match.length());
        output.append(input, last_pos, match_pos - last_pos);

        std::string key = match[1].str();
        bool replaced = false;
        for (const auto& [name, value] : replacements) {
            if (name == key) {
                output.append(value);
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            output.append(input, match_pos, match_len);
        }
        last_pos = match_pos + match_len;
    }
    output.append(input, last_pos, input.size() - last_pos);
    return output;
}

bool install_distutils_patch(int version_major, int version_minor) noexcept {
    return std::make_pair(version_major, version_minor) < std::make_pair(3, 10);
}

std::string relative_site_packages_path(const fs::path& purelib,
                                        const fs::path& platlib,
                                        const fs::path& scripts,
                                        std::string_view path_sep) {
    std::vector<fs::path> dirs;
    dirs.push_back(purelib);
    if (platlib != purelib) {
        dirs.push_back(platlib);
    }

    std::vector<std::string> parts;
    for (std::size_t i = 0; i < dirs.size(); ++i) {
        fs::path rel = fs_util::relative_to(dirs[i], scripts).value_or(dirs[i]);
        std::string s = fs_util::portable_display(rel);
        // Экранируем обратные слеши для строковых литералов активаторов (паритет с uv-virtualenv)
        std::string escaped;
        escaped.reserve(s.size());
        for (char c : s) {
            if (c == '\\') {
                escaped += "\\\\";
            } else {
                escaped.push_back(c);
            }
        }
        parts.push_back(std::move(escaped));
    }

    std::string joined;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) joined.append(path_sep);
        joined.append(parts[i]);
    }
    return joined;
}

namespace {

std::string escape_ascii_bytes(std::string_view s) {
    std::ostringstream out;
    for (unsigned char c : s) {
        if (c >= 0x20 && c <= 0x7E && c != '\\' && c != '"' && c != '\'') {
            out << static_cast<char>(c);
        } else if (c == '\\') {
            out << "\\\\";
        } else if (c == '"') {
            out << "\\\"";
        } else if (c == '\n') {
            out << "\\n";
        } else if (c == '\r') {
            out << "\\r";
        } else if (c == '\t') {
            out << "\\t";
        } else {
            out << "\\x" << std::hex << (c < 16 ? "0" : "") << static_cast<int>(c);
        }
    }
    return out.str();
}

const char* activator_template_for(const std::string& name) {
    if (name == "activate") return templates::ACTIVATE_TEMPLATE;
    if (name == "activate.csh") return templates::ACTIVATE_CSH_TEMPLATE;
    if (name == "activate.fish") return templates::ACTIVATE_FISH_TEMPLATE;
    if (name == "activate.nu") return templates::ACTIVATE_NU_TEMPLATE;
    if (name == "activate.xsh") return templates::ACTIVATE_XSH_TEMPLATE;
    if (name == "activate.ps1") return templates::ACTIVATE_PS1_TEMPLATE;
    if (name == "activate.bat") return templates::ACTIVATE_BAT_TEMPLATE;
    if (name == "deactivate.bat") return templates::DEACTIVATE_BAT_TEMPLATE;
    if (name == "pydoc.bat") return templates::PYDOC_BAT_TEMPLATE;
    if (name == "activate_this.py") return templates::ACTIVATE_THIS_PY_TEMPLATE;
    return nullptr;
}

const std::vector<std::string>& all_activate_script_names() {
    static const std::vector<std::string> names = {
        "activate",
        "activate.csh",
        "activate.fish",
        "activate.nu",
        "activate.xsh",
        "activate.ps1",
        "activate.bat",
        "deactivate.bat",
        "pydoc.bat",
        "activate_this.py",
    };
    return names;
}

} // namespace

std::string generate_activate_script_by_name(const std::string& script_name,
                                             const fs::path& location,
                                             const fs::path& purelib,
                                             const fs::path& platlib,
                                             const fs::path& scripts,
                                             const std::optional<std::string>& resolved_prompt,
                                             bool relocatable,
                                             Platform plt) {
    const char* tmpl_ptr = activator_template_for(script_name);
    if (!tmpl_ptr) {
        return {};
    }

    const bool is_windows = (plt == Platform::Windows);
    const std::string path_sep = is_windows ? ";" : ":";
    const std::string bin_name = platform_bin_dir(plt);
    const std::string location_string = fs_util::portable_display(location);

    const std::string relative_site_packages =
        relative_site_packages_path(purelib, platlib, scripts, path_sep);

    std::string virtual_env_dir;
    if (relocatable && script_name == "activate") {
        virtual_env_dir = R"VE('"$(dirname -- "$(dirname -- "$(realpath -- "$SCRIPT_PATH")")")"')VE";
    } else if (relocatable && script_name == "activate.bat") {
        virtual_env_dir = R"VE(%~dp0..)VE";
    } else if (!relocatable && script_name == "activate.bat") {
        // Batch-файлы используют двойные кавычки; одинарное POSIX-цитирование не применяется
        virtual_env_dir = location_string;
    } else if (relocatable && script_name == "activate.fish") {
        virtual_env_dir = R"VE('(dirname -- (dirname -- (realpath -- (status -f))))')VE";
    } else if (relocatable && script_name == "activate.nu") {
        virtual_env_dir = R"VE((path self | path dirname | path dirname))VE";
    } else if (!relocatable && script_name == "activate.nu") {
        virtual_env_dir = "'" + yv::shell::escape_posix_for_single_quotes(location_string) + "'";
    } else {
        // activate.ps1 уже релокируемый по умолчанию; остальные экранируются для одинарных кавычек
        virtual_env_dir = yv::shell::escape_posix_for_single_quotes(location_string);
    }

    const std::string raw_prompt = resolved_prompt.value_or("");
    std::string virtual_prompt;
    if (script_name == "activate.xsh") {
        virtual_prompt = "b\"" + escape_ascii_bytes(raw_prompt) + "\".decode(\"utf-8\")";
    } else {
        virtual_prompt = raw_prompt;
    }

    std::string effective_bin_name = bin_name;
    if (script_name == "activate.xsh") {
        effective_bin_name = "b\"" + escape_ascii_bytes(bin_name) + "\".decode(\"utf-8\")";
    }

    std::vector<std::pair<std::string, std::string>> replacements = {
        {"RELOCATABLE", relocatable ? "true" : "false"},
        {"VIRTUAL_ENV_DIR", virtual_env_dir},
        {"BIN_NAME", effective_bin_name},
        {"VIRTUAL_PROMPT", virtual_prompt},
        {"PATH_SEP", path_sep},
        {"RELATIVE_SITE_PACKAGES", relative_site_packages},
    };

    return render_template(tmpl_ptr, replacements);
}

// ============================================================
// Построение pyvenv.cfg
// ============================================================

PyVenvConfiguration build_pyvenv_cfg(const PythonInfo& info,
                                     const VenvCreateOptions& opts,
                                     const fs::path& python_home,
                                     bool using_minor_version_link) {
    PyVenvConfiguration cfg;
    cfg.home = fs_util::simplified_display(python_home);
    cfg.implementation = !info.platform_python_implementation.empty()
                             ? info.platform_python_implementation
                             : (info.implementation.empty() ? "CPython" : info.implementation);
    cfg.uv = yv::version();
    if (using_minor_version_link) {
        cfg.version_info = info.version_major + "." + info.version_minor;
    } else {
        cfg.version_info = info.version.empty()
                               ? (info.version_major + "." + info.version_minor + ".0")
                               : info.version;
    }
    cfg.python_version = info.version_major + "." + info.version_minor;
    cfg.include_system_site_packages = opts.system_site_packages;

    if (opts.relocatable) {
        cfg.relocatable = true;
    }
    if (opts.seed == Seed::Enabled) {
        cfg.seed = true;
    }
    if (auto resolved = opts.prompt.resolve(); resolved.has_value()) {
        cfg.prompt = *resolved;
    }
    if (opts.base_prefix.has_value()) {
        cfg.base_prefix = *opts.base_prefix;
    } else if (!info.base_prefix.empty()) {
        cfg.base_prefix = info.base_prefix;
    }
    if (opts.base_exec_prefix.has_value()) {
        cfg.base_exec_prefix = *opts.base_exec_prefix;
    } else if (!info.base_exec_prefix.empty()) {
        cfg.base_exec_prefix = info.base_exec_prefix;
    }
    if (opts.base_executable_override.has_value()) {
        cfg.base_executable = *opts.base_executable_override;
    } else if (!info.base_executable.empty()) {
        cfg.base_executable = info.base_executable;
    }

    return cfg;
}

// ============================================================
// VirtualEnvironment::create (полный паритет с virtualenv.rs)
// ============================================================

VirtualEnvironment VirtualEnvironment::create(const VenvCreateOptions& options) {
    if (options.location.empty()) {
        throw VirtualenvError::io("Virtual environment location must not be empty");
    }

    // Определяем платформу и информацию об интерпретаторе.
    Platform plt = options.target_platform.value_or(detect_platform());
    PythonInfo info;
    if (options.python_info.has_value()) {
        info = *options.python_info;
    } else {
        info = discover_python(options.python_executable.string());
    }

    // Определяем base_python (аналог virtualenv.rs L81-90).
    fs::path base_python;
    if (options.base_executable.has_value() && !options.base_executable->empty()) {
        base_python = *options.base_executable;
    } else if (!info.base_executable.empty()) {
        base_python = fs::path(info.base_executable);
    } else if (!info.executable.empty()) {
        base_python = fs::path(info.executable);
    } else {
        throw VirtualenvError::not_found(options.python_executable.string());
    }

    // Вычисляем абсолютный путь ДО проверки/удаления существующего каталога (защита CWD).
    std::error_code abs_ec;
    fs::path absolute = fs::absolute(options.location, abs_ec);
    if (abs_ec) {
        throw VirtualenvError::io("Failed to resolve absolute path for `" +
                                  options.location.string() + "`: " + abs_ec.message());
    }
    absolute = absolute.lexically_normal();
    if (absolute.filename().empty() && absolute.has_parent_path()) {
        absolute = absolute.parent_path();
    }

    // Проверка валидности UTF-8 пути (на Linux всегда валидно, но проверяем на пустоту).
    if (fs_util::simplified_display(absolute).empty()) {
        throw VirtualenvError::non_utf8_path(absolute);
    }

    // Вычисляем политику обработки существующего каталога.
    OnExisting on_existing = options.on_existing.value_or(
        OnExisting::from_args(options.allow_existing, options.clear, false, options.clear_non_virtualenv));

    // Проверяем существующий путь (аналог virtualenv.rs L116-200).
    std::error_code st_ec;
    fs::file_status st = fs::symlink_status(options.location, st_ec);
    if (!st_ec && st.type() != fs::file_type::not_found) {
        if (fs::is_regular_file(st)) {
            throw VirtualenvError::io("File exists at `" + fs_util::user_display(options.location) + "`");
        }
        if (fs::is_directory(st)) {
            if (dir_is_empty(options.location)) {
                // Пустой каталог допустим без очистки
            } else {
                bool is_virtualenv = fs_util::is_virtualenv_base(options.location);
                std::string name = is_virtualenv ? "virtual environment" : "directory";
                switch (on_existing.kind) {
                    case OnExisting::Kind::Allow:
                        break;
                    case OnExisting::Kind::Remove: {
                        if (!is_virtualenv &&
                            on_existing.reason.kind == RemovalReason::Kind::UserRequest &&
                            on_existing.reason.clear_non_virtualenv == ClearNonVirtualenv::Error) {
                            throw VirtualenvError::clear_non_virtualenv(options.location);
                        }
                        fs_util::clear_virtualenv(options.location);
                        break;
                    }
                    case OnExisting::Kind::Fail:
                        throw VirtualenvError::exists(name, options.location);
                    case OnExisting::Kind::Prompt: {
                        if (!is_virtualenv) {
                            throw VirtualenvError::exists(name, options.location);
                        }
                        if (!stderr_is_tty()) {
                            throw VirtualenvError::exists(name, options.location);
                        }
                        std::string prompt_msg = "A " + name + " already exists at `" +
                                                 fs_util::user_display(options.location) +
                                                 "`. Do you want to replace it?";
                        std::string hint_msg = "Use the `--clear` flag or set `UV_VENV_CLEAR=1` to skip this prompt";
                        bool confirmed = yv::console::confirm_with_hint(prompt_msg, hint_msg, true);
                        if (!confirmed) {
                            throw VirtualenvError::exists(name, options.location);
                        }
                        fs_util::clear_virtualenv(options.location);
                        break;
                    }
                }
            }
        } else {
            throw VirtualenvError::io("Object already exists at `" +
                                      fs_util::user_display(options.location) + "`");
        }
    } else if (st_ec && st_ec != std::errc::no_such_file_or_directory) {
        throw VirtualenvError::io("Failed to inspect `" + options.location.string() + "`: " + st_ec.message());
    } else {
        ensure_directory(options.location);
    }

    const fs::path location = absolute;
    const std::string bin_name = platform_bin_dir(plt);
    const std::string exe_ext(exe_suffix(plt));
    const fs::path scripts = location / bin_name;

    // CACHEDIR.TAG и .gitignore (паритет с virtualenv.rs L215-218)
    fs_util::ensure_cache_dir_tag(location);
    if (!fs_util::write_atomic_sync(location / ".gitignore", "*")) {
        throw VirtualenvError::io("Failed to write `.gitignore` in `" + location.string() + "`");
    }

    // home = родительская директория базового исполняемого файла Python (PEP 405)
    if (!base_python.has_parent_path()) {
        throw VirtualenvError::io("The Python interpreter needs to have a parent directory");
    }
    const fs::path python_home = base_python.parent_path();

    // Создаём каталог скриптов и ссылки/копии исполняемых файлов Python
    ensure_directory(scripts);
    const fs::path executable = scripts / ("python" + exe_ext);

    const bool prefer_symlinks = plt != Platform::Windows;
    if (plt != Platform::Windows) {
        install_python_link_or_copy(base_python, executable, prefer_symlinks);
        install_python_link_or_copy("python", scripts / ("python" + info.version_major), prefer_symlinks);
        std::string minor_name = "python" + info.version_major + "." + info.version_minor;
        install_python_link_or_copy("python", scripts / minor_name, prefer_symlinks);
        if (info.gil_disabled) {
            install_python_link_or_copy("python", scripts / (minor_name + "t"), prefer_symlinks);
        }
        if (info.implementation == "pypy") {
            install_python_link_or_copy("python", scripts / ("pypy" + info.version_major), prefer_symlinks);
            install_python_link_or_copy("python", scripts / "pypy", prefer_symlinks);
        }
        if (info.implementation == "graalpy") {
            install_python_link_or_copy("python", scripts / "graalpy", prefer_symlinks);
        }
    } else {
        // Windows: симлинк/копия python.exe, pythonw.exe и версионированных обёрток
        install_python_link_or_copy(base_python, executable, prefer_symlinks);
        const fs::path pythonw = scripts / "pythonw.exe";
        fs::path base_pythonw = base_python;
        base_pythonw.replace_filename("pythonw.exe");
        if (path_exists_lexical(base_pythonw)) {
            install_python_link_or_copy(base_pythonw, pythonw, prefer_symlinks);
        }
        install_python_link_or_copy("python.exe", scripts / ("python" + info.version_major + ".exe"), prefer_symlinks);
        install_python_link_or_copy("python.exe",
                                    scripts / ("python" + info.version_major + "." + info.version_minor + ".exe"),
                                    prefer_symlinks);
        if (info.gil_disabled) {
            install_python_link_or_copy("python.exe",
                                        scripts / ("python" + info.version_major + "." + info.version_minor + "t.exe"),
                                        prefer_symlinks);
        }
    }

    // Схема каталогов (purelib, platlib, scripts, data, include)
    const std::string py_dir_name = "python" + info.version_major + "." + info.version_minor;
    const fs::path purelib_rel = fs::path("lib") / py_dir_name / "site-packages";
    const fs::path purelib = location / purelib_rel;
    const fs::path platlib = purelib;
    const fs::path data_dir = location;
    const fs::path include_dir = location / "include" / py_dir_name;

    // Рендеринг и запись всех скриптов активации (паритет с virtualenv.rs L468-543)
    const std::optional<std::string> resolved_prompt = options.prompt.resolve();
    for (const std::string& script_name : all_activate_script_names()) {
        // csh не умеет определять путь собственного скрипта, поэтому при --relocatable пропускается
        if (options.relocatable && script_name == "activate.csh") {
            continue;
        }
        std::string content = generate_activate_script_by_name(
            script_name, location, purelib, platlib, scripts, resolved_prompt, options.relocatable, plt);
        if (content.empty()) {
            continue;
        }
        // Нормализуем переводы строк в LF (upstream шаблоны используют LF)
        if (!fs_util::write_atomic_sync(scripts / script_name, content)) {
            throw VirtualenvError::io("Failed to write activation script `" + script_name + "`");
        }
    }

    // Генерация и запись pyvenv.cfg
    PyVenvConfiguration cfg = build_pyvenv_cfg(info, options, python_home, false);
    cfg.write_to(location / "pyvenv.cfg");

    // Создание каталога site-packages
    ensure_directory(purelib);

    // Создание симлинка lib64 -> lib на 64-битном Unix (кроме macOS)
    if (plt != Platform::Windows && info.is_64bit() && info.os_name == "posix" &&
        info.sys_platform != "darwin") {
        fs::path lib64_path = location / "lib64";
        std::error_code ec;
        if (!path_exists_lexical(lib64_path)) {
            fs::create_symlink("lib", lib64_path, ec);
            if (ec && ec != std::errc::file_exists) {
                throw VirtualenvError::io("Failed to create `lib64` symlink: " + ec.message());
            }
        }
    }

    // Патч _virtualenv.py и _virtualenv.pth для Python < 3.10
    if (install_distutils_patch(info.version_major_int, info.version_minor_int)) {
        if (!fs_util::write_atomic_sync(purelib / "_virtualenv.py", templates::VIRTUALENV_PATCH)) {
            throw VirtualenvError::io("Failed to write `_virtualenv.py`");
        }
        if (!fs_util::write_atomic_sync(purelib / "_virtualenv.pth", "import _virtualenv")) {
            throw VirtualenvError::io("Failed to write `_virtualenv.pth`");
        }
    }

    VenvScheme scheme{purelib, platlib, scripts, data_dir, include_dir};
    return VirtualEnvironment(location, executable, base_python, std::move(scheme));
}

// ============================================================
// Совместимые обёртки и вспомогательные функции
// ============================================================

std::string generate_pyvenv_cfg(const PythonInfo& info,
                                const VenvOptions& opts) {
    VenvCreateOptions copt;
    copt.location = opts.path;
    copt.system_site_packages = opts.system_site_packages;
    copt.relocatable = opts.relocatable;
    copt.seed = (opts.with_pip || opts.with_setuptools) ? Seed::Enabled : Seed::Disabled;
    if (!opts.prompt.empty()) {
        copt.prompt = Prompt::static_text(opts.prompt);
    }
    fs::path home = info.base_executable.empty() ? fs::path(info.executable).parent_path()
                                                 : fs::path(info.base_executable).parent_path();
    return build_pyvenv_cfg(info, copt, home, false).to_string();
}

std::string generate_activate_script(const PythonInfo& info,
                                     const fs::path& venv_path,
                                     Platform plt) {
    std::string bin_name = platform_bin_dir(plt);
    fs::path scripts = venv_path / bin_name;
    std::string py_dir = "python" + info.version_major + "." + info.version_minor;
    fs::path purelib = venv_path / "lib" / py_dir / "site-packages";
    std::optional<std::string> prompt = venv_path.has_filename()
                                            ? std::optional<std::string>(venv_path.filename().string())
                                            : std::nullopt;
    return generate_activate_script_by_name("activate", venv_path, purelib, purelib, scripts,
                                            prompt, false, plt);
}

std::string generate_activate_fish(const PythonInfo& info,
                                   const fs::path& venv_path,
                                   Platform plt) {
    std::string bin_name = platform_bin_dir(plt);
    fs::path scripts = venv_path / bin_name;
    std::string py_dir = "python" + info.version_major + "." + info.version_minor;
    fs::path purelib = venv_path / "lib" / py_dir / "site-packages";
    std::optional<std::string> prompt = venv_path.has_filename()
                                            ? std::optional<std::string>(venv_path.filename().string())
                                            : std::nullopt;
    return generate_activate_script_by_name("activate.fish", venv_path, purelib, purelib, scripts,
                                            prompt, false, plt);
}

std::string generate_activate_csh(const PythonInfo& info,
                                  const fs::path& venv_path,
                                  Platform plt) {
    std::string bin_name = platform_bin_dir(plt);
    fs::path scripts = venv_path / bin_name;
    std::string py_dir = "python" + info.version_major + "." + info.version_minor;
    fs::path purelib = venv_path / "lib" / py_dir / "site-packages";
    std::optional<std::string> prompt = venv_path.has_filename()
                                            ? std::optional<std::string>(venv_path.filename().string())
                                            : std::nullopt;
    return generate_activate_script_by_name("activate.csh", venv_path, purelib, purelib, scripts,
                                            prompt, false, plt);
}

std::string generate_activate_ps1(const PythonInfo& info,
                                  const fs::path& venv_path,
                                  Platform plt) {
    std::string bin_name = platform_bin_dir(plt);
    fs::path scripts = venv_path / bin_name;
    std::string py_dir = "python" + info.version_major + "." + info.version_minor;
    fs::path purelib = venv_path / "lib" / py_dir / "site-packages";
    std::optional<std::string> prompt = venv_path.has_filename()
                                            ? std::optional<std::string>(venv_path.filename().string())
                                            : std::nullopt;
    return generate_activate_script_by_name("activate.ps1", venv_path, purelib, purelib, scripts,
                                            prompt, false, plt);
}

bool create(const fs::path& path,
            const std::string& python,
            bool seed,
            bool /*pip*/) {
    try {
        VenvCreateOptions opts;
        opts.location = path;
        opts.python_executable = python;
        opts.seed = seed_from_args(seed);
        opts.on_existing = OnExisting::remove(RemovalReason::user_request(ClearNonVirtualenv::Allow));
        VirtualEnvironment::create(opts);
        return true;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return false;
    }
}

VirtualEnvironment create_venv(const VenvCreateOptions& opts) {
    return VirtualEnvironment::create(opts);
}

int create_venv(const VenvOptions& opts) {
    try {
        VenvCreateOptions copt;
        copt.location = opts.path.empty() ? (fs_util::current_dir() / ".venv") : opts.path;
        if (!opts.python.empty()) {
            copt.python_executable = opts.python;
        }
        copt.system_site_packages = opts.system_site_packages;
        copt.relocatable = opts.relocatable;
        copt.seed = (opts.with_pip || opts.with_setuptools) ? Seed::Enabled : Seed::Disabled;
        copt.allow_existing = opts.allow_existing;
        copt.clear = opts.clear;
        if (!opts.prompt.empty()) {
            copt.prompt = Prompt::static_text(opts.prompt);
        }
        if (opts.clear) {
            copt.on_existing = OnExisting::remove(
                RemovalReason::user_request(opts.fail_on_existing ? ClearNonVirtualenv::Error
                                                                  : ClearNonVirtualenv::Allow));
        } else if (opts.allow_existing) {
            copt.on_existing = OnExisting::allow();
        } else if (opts.fail_on_existing) {
            copt.on_existing = OnExisting::fail();
        } else {
            copt.on_existing = OnExisting::prompt();
        }
        VirtualEnvironment::create(copt);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}

bool exists(const fs::path& path) {
    std::error_code ec;
    if (!fs::is_directory(path, ec)) {
        return false;
    }
    if (!fs::is_regular_file(path / "pyvenv.cfg", ec)) {
        return false;
    }
    fs::path bin_dir = path / platform_bin_dir(detect_platform());
    std::string exe_name = std::string("python") + std::string(exe_suffix(detect_platform()));
    return path_exists_lexical(bin_dir / exe_name);
}

std::optional<std::string> python_path(const fs::path& venv) {
    fs::path scripts = venv / platform_bin_dir(detect_platform());
    const std::string ext(exe_suffix(detect_platform()));
    const std::array<std::string, 2> names = {
        "python" + ext,
        "python3" + ext,
    };
    for (const auto& name : names) {
        fs::path candidate = scripts / name;
        if (path_exists_lexical(candidate)) {
            return candidate.string();
        }
    }
    // Поиск версионированного python3.X на Unix
    std::error_code ec;
    if (fs::is_directory(scripts, ec)) {
        for (const auto& entry : fs::directory_iterator(scripts, ec)) {
            std::string fname = entry.path().filename().string();
            if (fname.rfind("python3.", 0) == 0 && fname.find('t') == std::string::npos) {
                return entry.path().string();
            }
        }
    }
    return std::nullopt;
}

std::optional<std::string> venv_version(const fs::path& venv) {
    if (auto cfg = PyVenvConfiguration::from_dir(venv)) {
        if (cfg->version_info.has_value() && !cfg->version_info->empty()) {
            return cfg->version_info;
        }
        if (cfg->python_version.has_value() && !cfg->python_version->empty()) {
            return cfg->python_version;
        }
    }
    if (auto py = python_path(venv)) {
        auto res = yv::unix_util::run_subprocess({*py, "--version"});
        if (res.ok()) {
            std::string out = trim_ascii(res.stdout_str.empty() ? res.stderr_str : res.stdout_str);
            const std::string prefix = "Python ";
            if (out.rfind(prefix, 0) == 0) {
                return out.substr(prefix.size());
            }
            if (!out.empty()) {
                return out;
            }
        }
    }
    return std::nullopt;
}

} // namespace yv::virtualenv
