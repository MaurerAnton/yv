#include "yv/shell.hpp"
#include "yv/static.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unistd.h>
#include <sys/stat.h>

namespace yv::shell {

namespace {

std::optional<std::string> get_env(std::string_view name) {
    std::string key(name);
    const char* val = std::getenv(key.c_str());
    if (!val) return std::nullopt;
    return std::string(val);
}

std::string to_lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string backslash_escape(std::string_view s) {
    bool needs = false;
    for (char c : s) {
        if (c == '\\' || c == '"') {
            needs = true;
            break;
        }
    }
    if (!needs) return std::string(s);

    std::string escaped;
    escaped.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '\\' || c == '"') {
            escaped.push_back('\\');
        }
        escaped.push_back(c);
    }
    return escaped;
}

std::string backtick_escape(std::string_view s) {
    bool needs = false;
    for (char c : s) {
        if (c == '"' || c == '`' || c == '$') {
            needs = true;
            break;
        }
    }
    if (!needs) return std::string(s);

    std::string escaped;
    escaped.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '"' || c == '`' || c == '$') {
            escaped.push_back('`');
        }
        escaped.push_back(c);
    }
    return escaped;
}

std::optional<Shell> detect_from_parent_process() {
#if defined(__linux__)
    pid_t ppid = ::getppid();
    // Сначала пробуем /proc/<ppid>/exe
    std::error_code ec;
    auto exe_path = std::filesystem::read_symlink("/proc/" + std::to_string(ppid) + "/exe", ec);
    if (!ec && !exe_path.empty()) {
        if (auto sh = ShellMethods::from_shell_path(exe_path)) {
            return sh;
        }
    }
    // Затем /proc/<ppid>/comm
    std::ifstream comm("/proc/" + std::to_string(ppid) + "/comm");
    if (comm) {
        std::string name;
        std::getline(comm, name);
        while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) {
            name.pop_back();
        }
        if (!name.empty()) {
            return ShellMethods::from_shell_path(name);
        }
    }
#endif
    return std::nullopt;
}

std::filesystem::path get_home_dir() {
#ifdef _WIN32
    if (auto up = get_env("USERPROFILE")) return std::filesystem::path(*up);
#endif
    if (auto h = get_env("HOME")) return std::filesystem::path(*h);
    return {};
}

} // anonymous namespace

// ============================================================
// EnvModification
// ============================================================

std::string EnvModification::to_command(Shell shell) const {
    switch (kind) {
        case Kind::PrependPath: {
            auto cmd = ShellMethods::prepend_path(shell, path);
            return cmd.value_or("");
        }
        case Kind::AppendPath: {
            auto cmd = ShellMethods::append_path(shell, path);
            return cmd.value_or("");
        }
        case Kind::SetEnv: {
            switch (shell) {
                case Shell::Fish:
                    return "set -gx " + name + " \"" + backslash_escape(value) + "\"";
                case Shell::Powershell:
                    return "$env:" + name + " = \"" + backtick_escape(value) + "\"";
                case Shell::Cmd:
                    return "set " + name + "=\"" + backslash_escape(value) + "\"";
                case Shell::Csh:
                    return "setenv " + name + " \"" + backslash_escape(value) + "\"";
                case Shell::Nushell:
                    return "$env." + name + " = \"" + backslash_escape(value) + "\"";
                default:
                    return "export " + name + "=\"" + backslash_escape(value) + "\"";
            }
        }
    }
    return "";
}

// ============================================================
// ShellMethods
// ============================================================

std::optional<Shell> ShellMethods::from_str(std::string_view s) {
    std::string lower = to_lower(s);
    if (lower == "bash") return Shell::Bash;
    if (lower == "zsh") return Shell::Zsh;
    if (lower == "fish") return Shell::Fish;
    if (lower == "csh" || lower == "tcsh") return Shell::Csh;
    if (lower == "ksh") return Shell::Ksh;
    if (lower == "powershell" || lower == "pwsh" || lower == "powershell_ise") return Shell::Powershell;
    if (lower == "cmd" || lower == "cmd.exe") return Shell::Cmd;
    if (lower == "nu" || lower == "nushell") return Shell::Nushell;
    if (lower == "elvish") return Shell::Elvish;
    if (lower == "sh") return Shell::Sh;
    return std::nullopt;
}

std::optional<Shell> ShellMethods::from_shell_path(const std::filesystem::path& path) {
    std::string stem = path.stem().string();
    std::string lower = to_lower(stem);
    if (lower == "bash") return Shell::Bash;
    if (lower == "zsh") return Shell::Zsh;
    if (lower == "fish") return Shell::Fish;
    if (lower == "csh" || lower == "tcsh") return Shell::Csh;
    if (lower == "ksh") return Shell::Ksh;
    if (lower == "powershell" || lower == "powershell_ise" || lower == "pwsh") return Shell::Powershell;
    if (lower == "nu" || lower == "nushell") return Shell::Nushell;
    if (lower == "elvish") return Shell::Elvish;
    if (lower == "sh" || lower == "dash") return Shell::Sh;
    if (lower == "cmd") return Shell::Cmd;
    return std::nullopt;
}

std::optional<Shell> ShellMethods::from_env() {
    // Приоритет специфичных для оболочки переменных окружения (паритет с uv-shell).
    if (get_env(yv::statics::EnvVars::NU_VERSION).has_value()) return Shell::Nushell;
    if (get_env(yv::statics::EnvVars::FISH_VERSION).has_value()) return Shell::Fish;
    if (get_env(yv::statics::EnvVars::BASH_VERSION).has_value()) return Shell::Bash;
    if (get_env(yv::statics::EnvVars::ZSH_VERSION).has_value()) return Shell::Zsh;
    if (get_env(yv::statics::EnvVars::KSH_VERSION).has_value()) return Shell::Ksh;
    if (get_env("PSModulePath").has_value()) return Shell::Powershell;

    if (auto env_shell = get_env(yv::statics::EnvVars::SHELL)) {
        if (!env_shell->empty()) {
            if (auto sh = from_shell_path(std::filesystem::path(*env_shell))) {
                return sh;
            }
        }
    }

#ifdef _WIN32
    if (get_env(yv::statics::EnvVars::PROMPT).has_value()) {
        return Shell::Cmd;
    }
    return Shell::Powershell;
#else
    return detect_from_parent_process();
#endif
}

std::optional<Shell> ShellMethods::from_clap_env() {
    if (auto env_shell = get_env(yv::statics::EnvVars::SHELL)) {
        if (!env_shell->empty()) {
            return from_shell_path(std::filesystem::path(*env_shell));
        }
    }
    return std::nullopt;
}

bool ShellMethods::supports_update(Shell s) {
    if (s == Shell::Powershell || s == Shell::Cmd) {
        return true;
    }
    return !configuration_files(s).empty();
}

std::vector<std::filesystem::path> ShellMethods::configuration_files(Shell s) {
    auto home_dir = get_home_dir();
    if (home_dir.empty()) {
        return {};
    }

    switch (s) {
        case Shell::Bash: {
            for (const char* cand : {".bash_profile", ".bash_login", ".profile"}) {
                std::filesystem::path p = home_dir / cand;
                std::error_code ec;
                if (std::filesystem::is_regular_file(p, ec) && !ec) {
                    return {p, home_dir / ".bashrc"};
                }
            }
            return {home_dir / ".bash_profile", home_dir / ".bashrc"};
        }
        case Shell::Ksh:
            return {home_dir / ".profile", home_dir / ".kshrc"};
        case Shell::Zsh: {
            std::optional<std::filesystem::path> zdotdir;
            if (auto zd = get_env(yv::statics::EnvVars::ZDOTDIR)) {
                if (!zd->empty()) {
                    zdotdir = std::filesystem::path(*zd);
                }
            }
            if (zdotdir.has_value()) {
                auto zshenv = *zdotdir / ".zshenv";
                std::error_code ec;
                if (std::filesystem::is_regular_file(zshenv, ec) && !ec) {
                    return {zshenv};
                }
            }
            auto home_zshenv = home_dir / ".zshenv";
            {
                std::error_code ec;
                if (std::filesystem::is_regular_file(home_zshenv, ec) && !ec) {
                    return {home_zshenv};
                }
            }
            if (zdotdir.has_value()) {
                return {*zdotdir / ".zshenv"};
            }
            return {home_zshenv};
        }
        case Shell::Fish: {
            if (auto xdg = get_env(yv::statics::EnvVars::XDG_CONFIG_HOME)) {
                if (!xdg->empty()) {
                    return {std::filesystem::path(*xdg) / "fish" / "config.fish"};
                }
            }
            return {home_dir / ".config" / "fish" / "config.fish"};
        }
        case Shell::Csh:
            return {home_dir / ".cshrc", home_dir / ".login"};
        case Shell::Sh:
            return {home_dir / ".profile"};
        case Shell::Elvish: {
            if (auto xdg = get_env(yv::statics::EnvVars::XDG_CONFIG_HOME)) {
                if (!xdg->empty()) {
                    return {std::filesystem::path(*xdg) / "elvish" / "rc.elv"};
                }
            }
            return {home_dir / ".config" / "elvish" / "rc.elv"};
        }
        case Shell::Nushell:
        case Shell::Powershell:
        case Shell::Cmd:
            return {};
    }
    return {};
}

bool ShellMethods::contains_path(const std::filesystem::path& path) {
    auto home_dir = get_home_dir();
    auto path_env = get_env(yv::statics::EnvVars::PATH);
    if (!path_env) return false;

    std::error_code ec_target;
    auto target_status = std::filesystem::status(path, ec_target);
    bool target_ok = !ec_target;

    std::size_t start = 0;
    const std::string& s = *path_env;
    while (start <= s.size()) {
        std::size_t sep = s.find(':', start);
        std::string entry = (sep == std::string::npos) ? s.substr(start) : s.substr(start, sep - start);
        if (!entry.empty()) {
            std::filesystem::path p(entry);
            if (!home_dir.empty() && !entry.empty() && entry[0] == '~') {
                if (entry == "~") {
                    p = home_dir;
                } else if (entry.size() >= 2 && (entry[1] == '/' || entry[1] == '\\')) {
                    p = home_dir / entry.substr(2);
                }
            }
            std::error_code ec;
            if (std::filesystem::equivalent(path, p, ec) && !ec) {
                return true;
            }
            if (!target_ok) {
                if (std::filesystem::weakly_canonical(path, ec) == std::filesystem::weakly_canonical(p, ec)) {
                    return true;
                }
            }
        }
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
    return false;
}

std::optional<std::string> ShellMethods::prepend_path(Shell s, const std::filesystem::path& path) {
    std::string disp = path.string();
    switch (s) {
        case Shell::Nushell:
            return std::nullopt;
        case Shell::Bash:
        case Shell::Zsh:
        case Shell::Ksh:
        case Shell::Sh:
            return "export PATH=\"" + backslash_escape(disp) + ":$PATH\"";
        case Shell::Fish:
            return "fish_add_path \"" + backslash_escape(disp) + "\"";
        case Shell::Csh:
            return "setenv PATH \"" + backslash_escape(disp) + ":$PATH\"";
        case Shell::Elvish:
            return "set-env PATH \"" + backslash_escape(disp) + ":$E:PATH\"";
        case Shell::Powershell:
            return "$env:PATH = \"" + backtick_escape(disp) + ";$env:PATH\"";
        case Shell::Cmd:
            return "set PATH=\"" + backslash_escape(disp) + ";%PATH%\"";
    }
    return std::nullopt;
}

std::optional<std::string> ShellMethods::append_path(Shell s, const std::filesystem::path& path) {
    std::string disp = path.string();
    switch (s) {
        case Shell::Nushell:
            return std::nullopt;
        case Shell::Bash:
        case Shell::Zsh:
        case Shell::Ksh:
        case Shell::Sh:
            return "export PATH=\"$PATH:" + backslash_escape(disp) + "\"";
        case Shell::Fish:
            return "fish_add_path -a \"" + backslash_escape(disp) + "\"";
        case Shell::Csh:
            return "setenv PATH \"$PATH:" + backslash_escape(disp) + "\"";
        case Shell::Elvish:
            return "set-env PATH \"$E:PATH:" + backslash_escape(disp) + "\"";
        case Shell::Powershell:
            return "$env:PATH = \"$env:PATH;" + backtick_escape(disp) + "\"";
        case Shell::Cmd:
            return "set PATH=\"%PATH%;" + backslash_escape(disp) + "\"";
    }
    return std::nullopt;
}

std::string ShellMethods::quote(Shell s, const std::filesystem::path& path) {
    if (s == Shell::Powershell || s == Shell::Cmd) {
        return shlex_windows(path.string(), s);
    }
    return shlex_posix(path.string());
}

std::string ShellMethods::modify(Shell s, const EnvModification& mod) {
    return mod.to_command(s);
}

std::string ShellMethods::activate_command(Shell s, const std::filesystem::path& venv_path) {
    std::string base = venv_path.string();
    switch (s) {
        case Shell::Fish:
            return "source " + base + "/bin/activate.fish";
        case Shell::Csh:
            return "source " + base + "/bin/activate.csh";
        case Shell::Nushell:
            return "overlay use " + base + "/bin/activate.nu";
        case Shell::Powershell:
            return ". \"" + base + "/Scripts/activate.ps1\"";
        case Shell::Cmd:
            return "\"" + base + "\\Scripts\\activate.bat\"";
        case Shell::Elvish:
            return "eval (slurp <" + base + "/bin/activate.elv)";
        default:
            return "source " + base + "/bin/activate";
    }
}

std::string ShellMethods::to_string(Shell s) {
    switch (s) {
        case Shell::Bash: return "Bash";
        case Shell::Fish: return "Fish";
        case Shell::Powershell: return "PowerShell";
        case Shell::Cmd: return "Command Prompt";
        case Shell::Zsh: return "Zsh";
        case Shell::Nushell: return "Nushell";
        case Shell::Csh: return "Csh";
        case Shell::Ksh: return "Ksh";
        case Shell::Elvish: return "Elvish";
        case Shell::Sh: return "Sh";
    }
    return "Bash";
}

std::string shell_name(Shell s) {
    return ShellMethods::to_string(s);
}

std::string quote_for_shell(Shell s, const std::filesystem::path& path) {
    return ShellMethods::quote(s, path);
}

std::optional<Shell> parse_shell(std::string_view s) {
    return ShellMethods::from_str(s);
}

// ============================================================
// shlex / quoting
// ============================================================

std::string escape_posix_for_single_quotes(std::string_view s) {
    if (s.find('\'') == std::string_view::npos) {
        return std::string(s);
    }
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\'') {
            out += "'\"'\"'";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string shlex_posix(std::string_view executable) {
    // Разрешённые неэкранируемые символы из Python shlex.quote / uv-shell.
    auto is_safe = [](unsigned char b) -> bool {
        if (std::isalnum(b)) return true;
        static constexpr std::string_view safe_chars = "@%+=:,./-_";
        return safe_chars.find(static_cast<char>(b)) != std::string_view::npos;
    };

    bool all_safe = !executable.empty();
    if (all_safe) {
        for (char c : executable) {
            if (!is_safe(static_cast<unsigned char>(c))) {
                all_safe = false;
                break;
            }
        }
    }
    if (all_safe) {
        return std::string(executable);
    }
    return "'" + escape_posix_for_single_quotes(executable) + "'";
}

std::string shlex_windows(std::string_view executable, Shell shell) {
    if (executable.find(' ') != std::string_view::npos) {
        if (shell == Shell::Powershell) {
            return "& \"" + std::string(executable) + "\"";
        }
        return "\"" + std::string(executable) + "\"";
    }
    return std::string(executable);
}

// ============================================================
// update_configuration_file
// ============================================================

ConfigurationUpdate update_configuration_file(const std::filesystem::path& path,
                                                std::string_view command) {
    std::error_code ec;
    bool exists = std::filesystem::exists(path, ec) && !ec;
    if (exists) {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            throw std::runtime_error("Failed to read configuration file: " + path.string());
        }
        std::ostringstream oss;
        oss << in.rdbuf();
        std::string contents = oss.str();

        // Проверяем некомментированные строки на наличие команды.
        std::istringstream lines(contents);
        std::string line;
        while (std::getline(lines, line)) {
            std::size_t s = 0;
            while (s < line.size() && std::isspace(static_cast<unsigned char>(line[s]))) ++s;
            if (s < line.size() && line[s] == '#') continue;
            if (line.find(command) != std::string::npos) {
                return ConfigurationUpdate::Unchanged;
            }
        }

        // Дописываем команду с комментарием # uv.
        std::string new_contents = contents;
        new_contents += "\n# uv\n";
        new_contents += std::string(command);
        new_contents += "\n";

        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("Failed to write configuration file: " + path.string());
        }
        out.write(new_contents.data(), static_cast<std::streamsize>(new_contents.size()));
        return ConfigurationUpdate::Updated;
    }

    // Создаём новый файл при необходимости.
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("Failed to create configuration file: " + path.string());
    }
    std::string created = "# uv\n" + std::string(command) + "\n";
    out.write(created.data(), static_cast<std::streamsize>(created.size()));
    return ConfigurationUpdate::Created;
}

// ============================================================
// WindowsRunnable
// ============================================================

std::vector<std::string> WindowsRunnable::from_script_path(const std::filesystem::path& script_path,
                                                           std::string_view runnable_name) {
    std::string name(runnable_name);
    std::filesystem::path full = script_path / name;
    std::string ext = full.extension().string();
    if (!ext.empty() && ext[0] == '.') ext = ext.substr(1);
    std::string lower_ext = to_lower(ext);

    auto make_cmd = [&](const std::string& kind, const std::filesystem::path& file) -> std::vector<std::string> {
        if (kind == "exe") {
            return {file.string()};
        }
        if (kind == "ps1") {
            return {"powershell", "-NoLogo", "-File", file.string()};
        }
        if (kind == "cmd" || kind == "bat") {
            return {"cmd", "/q", "/c", file.string()};
        }
        return {name};
    };

    std::error_code ec;
    if ((lower_ext == "exe" || lower_ext == "ps1" || lower_ext == "cmd" || lower_ext == "bat") &&
        std::filesystem::is_regular_file(full, ec) && !ec) {
        return make_cmd(lower_ext, full);
    }

    for (const char* try_ext : {"exe", "ps1", "cmd", "bat"}) {
        std::filesystem::path cand = script_path / (name + "." + try_ext);
        if (std::filesystem::is_regular_file(cand, ec) && !ec) {
            return make_cmd(try_ext, cand);
        }
    }

    return {name};
}

// ============================================================
// Совместимость со старыми API
// ============================================================

std::string detect() {
    if (auto sh = ShellMethods::from_env()) {
        switch (*sh) {
            case Shell::Bash: return "bash";
            case Shell::Zsh: return "zsh";
            case Shell::Fish: return "fish";
            case Shell::Csh: return "csh";
            case Shell::Ksh: return "ksh";
            case Shell::Nushell: return "nu";
            case Shell::Powershell: return "pwsh";
            case Shell::Cmd: return "cmd";
            case Shell::Elvish: return "elvish";
            case Shell::Sh: return "sh";
        }
    }
    if (const char* s = std::getenv("SHELL")) {
        std::string sh(s);
        auto p = sh.rfind('/');
        return p != std::string::npos ? sh.substr(p + 1) : sh;
    }
    return "bash";
}

std::string activate_cmd(const std::string& venv_path, const std::string& shell_name_str) {
    if (shell_name_str == "fish") {
        return "source " + venv_path + "/bin/activate.fish";
    }
    if (shell_name_str == "csh" || shell_name_str == "tcsh") {
        return "source " + venv_path + "/bin/activate.csh";
    }
    if (shell_name_str == "nu" || shell_name_str == "nushell") {
        return "overlay use " + venv_path + "/bin/activate.nu";
    }
    if (shell_name_str == "powershell" || shell_name_str == "pwsh") {
        return ". \"" + venv_path + "/Scripts/activate.ps1\"";
    }
    if (shell_name_str == "cmd") {
        return "\"" + venv_path + "\\Scripts\\activate.bat\"";
    }
    if (shell_name_str == "elvish") {
        return "eval (slurp <" + venv_path + "/bin/activate.elv)";
    }
    return "source " + venv_path + "/bin/activate";
}

} // namespace yv::shell
