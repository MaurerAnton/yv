#include "yv/cli/parser.hpp"
#include "parse_internal.hpp"

#include <CLI/CLI.hpp>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace yv::cli {

namespace {

// Извлечь базовое имя исполняемого файла без каталога и расширения .exe.
std::string executable_basename(const std::string& argv0) {
    std::filesystem::path p(argv0);
    std::string name = p.filename().string();
    auto dot = name.rfind('.');
    if (dot != std::string::npos && dot > 0) {
        std::string ext = name.substr(dot);
        if (ext == ".exe" || ext == ".EXE") {
            name = name.substr(0, dot);
        }
    }
    return name;
}

// Множество всех распознаваемых верхнеуровневых команд uv 0.14.0.
const std::unordered_set<std::string>& known_top_commands() {
    static const std::unordered_set<std::string> cmds = {
        "run", "init", "add", "remove", "sync", "lock", "export", "tree",
        "version", "format", "audit", "build", "publish", "venv",
        "pip", "tool", "python", "cache", "auth", "workspace", "self",
        "generate-shell-completion", "build-backend", "help"
    };
    return cmds;
}

// Группы, содержащие вложенные подкоманды.
bool is_command_group(const std::string& cmd) {
    return cmd == "pip" || cmd == "tool" || cmd == "python" ||
           cmd == "cache" || cmd == "auth" || cmd == "workspace" ||
           cmd == "self" || cmd == "build-backend";
}

// Разбор ведущих глобальных флагов начиная с позиции start.
// Возвращает индекс первого не-глобального токена.
std::size_t consume_leading_globals(const std::vector<std::string>& tokens,
                                    std::size_t start,
                                    GlobalArgs& g,
                                    detail::GlobalBindings& gb,
                                    std::string& error) {
    std::size_t i = start;
    while (i < tokens.size()) {
        const std::string& tok = tokens[i];
        if (tok == "--" || tok == "-h" || tok == "--help" ||
            tok == "-V" || tok == "--version") {
            break;
        }
        if (!tok.starts_with("-")) {
            break;
        }
        if (known_top_commands().contains(tok)) {
            break;
        }
        // Короткие флаги -q, -v, -qq, -vv, -C path, -Cpath.
        if (tok.size() > 1 && tok[0] == '-' && tok[1] != '-') {
            bool all_qv = true;
            for (std::size_t k = 1; k < tok.size(); ++k) {
                if (tok[k] != 'q' && tok[k] != 'v') {
                    all_qv = false;
                    break;
                }
            }
            if (all_qv) {
                for (std::size_t k = 1; k < tok.size(); ++k) {
                    if (tok[k] == 'q') ++g.quiet;
                    else ++g.verbose;
                }
                ++i;
                continue;
            }
            if (tok == "-C") {
                if (i + 1 >= tokens.size()) {
                    error = "option '-C,--directory' requires a value";
                    return tokens.size();
                }
                g.directory = std::filesystem::path(tokens[i + 1]);
                i += 2;
                continue;
            }
            if (tok.starts_with("-C") && tok.size() > 2) {
                g.directory = std::filesystem::path(tok.substr(2));
                ++i;
                continue;
            }
            break;
        }
        // Длинные флаги с '=' или отдельным аргументом.
        std::string key = tok;
        std::optional<std::string> inline_val;
        if (auto eq = tok.find('='); eq != std::string::npos) {
            key = tok.substr(0, eq);
            inline_val = tok.substr(eq + 1);
        }
        const auto read_value = [&](std::optional<std::string>& out) -> bool {
            if (inline_val) {
                out = *inline_val;
                return true;
            }
            if (i + 1 >= tokens.size()) {
                error = "option '" + key + "' requires a value";
                return false;
            }
            out = tokens[++i];
            return true;
        };
        if (key == "--quiet") { ++g.quiet; ++i; continue; }
        if (key == "--verbose") { ++g.verbose; ++i; continue; }
        if (key == "--no-color") { g.no_color = true; ++i; continue; }
        if (key == "--no-config") { g.no_config = true; ++i; continue; }
        if (key == "--no-cache") { g.no_cache = true; ++i; continue; }
        if (key == "--offline") { g.offline = true; ++i; continue; }
        if (key == "--managed-python") { g.managed_python = true; ++i; continue; }
        if (key == "--no-managed-python") { g.no_managed_python = true; ++i; continue; }
        if (key == "--preview") { g.preview = true; ++i; continue; }
        if (key == "--all-preview-features") { g.all_preview_features = true; ++i; continue; }
        if (key == "--native-tls") { g.native_tls = true; ++i; continue; }
        if (key == "--no-progress") { g.no_progress = true; ++i; continue; }
        if (key == "--show-settings") { g.show_settings = true; ++i; continue; }
        if (key == "--refresh") { g.refresh = true; ++i; continue; }
        if (key == "--color") {
            std::optional<std::string> v;
            if (!read_value(v)) return tokens.size();
            gb.color = *v;
            ++i;
            continue;
        }
        if (key == "--config-file") {
            std::optional<std::string> v;
            if (!read_value(v)) return tokens.size();
            g.config_file = std::filesystem::path(*v);
            ++i;
            continue;
        }
        if (key == "--cache-dir") {
            std::optional<std::string> v;
            if (!read_value(v)) return tokens.size();
            g.cache_dir = std::filesystem::path(*v);
            ++i;
            continue;
        }
        if (key == "--python-preference") {
            std::optional<std::string> v;
            if (!read_value(v)) return tokens.size();
            gb.python_preference = *v;
            ++i;
            continue;
        }
        if (key == "--python-downloads") {
            std::optional<std::string> v;
            if (!read_value(v)) return tokens.size();
            gb.python_downloads = *v;
            ++i;
            continue;
        }
        if (key == "--directory" || key == "--project") {
            std::optional<std::string> v;
            if (!read_value(v)) return tokens.size();
            if (key == "--directory") g.directory = std::filesystem::path(*v);
            else g.project = std::filesystem::path(*v);
            ++i;
            continue;
        }
        if (key == "--preview-features") {
            std::optional<std::string> v;
            if (!read_value(v)) return tokens.size();
            auto parts = split_comma_list(*v);
            g.preview_features.insert(g.preview_features.end(), parts.begin(), parts.end());
            ++i;
            continue;
        }
        if (key == "--allow-insecure-host") {
            std::optional<std::string> v;
            if (!read_value(v)) return tokens.size();
            auto parts = split_comma_list(*v);
            g.allow_insecure_host.insert(g.allow_insecure_host.end(), parts.begin(), parts.end());
            ++i;
            continue;
        }
        break;
    }
    return i;
}

// Проверка наличия -h/--help в аргументах команды до разделителя "--".
bool has_help_flag(const std::vector<std::string>& tokens) {
    for (const auto& tok : tokens) {
        if (tok == "--") break;
        if (tok == "-h" || tok == "--help") return true;
    }
    return false;
}

}  // namespace

ParseResult parse(const std::vector<std::string>& raw_args) {
    std::vector<const char*> ptrs;
    ptrs.reserve(raw_args.size());
    for (const auto& s : raw_args) ptrs.push_back(s.c_str());
    return parse(static_cast<int>(ptrs.size()), ptrs.data());
}

ParseResult parse(int argc, const char* const* argv) {
    const std::vector<std::string> env = detail::collect_process_env();
    return parse(argc, argv, env);
}

ParseResult parse(int argc, const char* const* argv,
                  const std::vector<std::string>& env) {
    ParseResult res;
    if (argc <= 0 || argv == nullptr || argv[0] == nullptr) {
        res.error = "missing executable name";
        res.exit_code = 2;
        return res;
    }

    std::vector<std::string> tokens;
    tokens.reserve(static_cast<std::size_t>(argc));
    for (int i = 1; i < argc; ++i) {
        tokens.emplace_back(argv[i] != nullptr ? argv[i] : "");
    }

    // Автоматический алиас uvx / yvx -> tool run.
    const std::string prog_name = executable_basename(argv[0]);
    if (prog_name == "uvx" || prog_name == "yvx") {
        tokens.insert(tokens.begin(), "tool");
        tokens.insert(tokens.begin() + 1, "run");
    }

    GlobalArgs global;
    detail::apply_global_env(global, env);

    if (tokens.empty()) {
        CliResult out;
        out.global = global;
        out.command = HelpArgs{};
        out.subcommand_path = "help";
        res.ok = true;
        res.value = std::move(out);
        return res;
    }

    if (tokens.size() == 1 && (tokens[0] == "-V" || tokens[0] == "--version")) {
        CliResult out;
        out.global = global;
        out.command = VersionArgs{};
        out.subcommand_path = "version";
        res.ok = true;
        res.value = std::move(out);
        return res;
    }
    if (tokens.size() == 1 && (tokens[0] == "-h" || tokens[0] == "--help")) {
        CliResult out;
        out.global = global;
        out.command = HelpArgs{};
        out.subcommand_path = "help";
        res.ok = true;
        res.value = std::move(out);
        return res;
    }

    detail::GlobalBindings gb;
    std::size_t cmd_idx = consume_leading_globals(tokens, 0, global, gb, res.error);
    std::string bind_err;
    if (!detail::finalize_global_bindings(global, gb, bind_err)) {
        res.error = bind_err;
        res.exit_code = 2;
        return res;
    }
    if (!res.error.empty()) {
        res.exit_code = 2;
        return res;
    }

    if (cmd_idx >= tokens.size()) {
        res.error = "missing command";
        res.exit_code = 2;
        return res;
    }

    const std::string& cmd = tokens[cmd_idx];
    std::vector<std::string> cmd_tokens(tokens.begin() + static_cast<std::ptrdiff_t>(cmd_idx + 1),
                                        tokens.end());

    if (cmd == "help") {
        CliResult out;
        out.global = global;
        out.command = HelpArgs{cmd_tokens};
        out.subcommand_path = "help";
        res.ok = true;
        res.value = std::move(out);
        return res;
    }
    if (cmd == "--help" || cmd == "-h") {
        CliResult out;
        out.global = global;
        out.command = HelpArgs{};
        out.subcommand_path = "help";
        res.ok = true;
        res.value = std::move(out);
        return res;
    }
    if (cmd == "--version" || cmd == "-V") {
        CliResult out;
        out.global = global;
        out.command = VersionArgs{};
        out.subcommand_path = "version";
        res.ok = true;
        res.value = std::move(out);
        return res;
    }
    if (!known_top_commands().contains(cmd)) {
        res.error = "unrecognized subcommand '" + cmd + "'";
        res.exit_code = 2;
        return res;
    }

    // Для групповых команд вычитываем ведущие глобальные флаги до имени вложенной команды.
    if (is_command_group(cmd) && !cmd_tokens.empty()) {
        std::size_t sub_idx = consume_leading_globals(cmd_tokens, 0, global, gb, res.error);
        if (!detail::finalize_global_bindings(global, gb, bind_err)) {
            res.error = bind_err;
            res.exit_code = 2;
            return res;
        }
        if (!res.error.empty()) {
            res.exit_code = 2;
            return res;
        }
        if (sub_idx > 0) {
            std::vector<std::string> trimmed(cmd_tokens.begin() + static_cast<std::ptrdiff_t>(sub_idx),
                                             cmd_tokens.end());
            cmd_tokens = std::move(trimmed);
        }
    }

    // Обработка -h / --help на любом уровне вложенности.
    if (has_help_flag(cmd_tokens)) {
        HelpArgs help;
        help.command.push_back(cmd);
        if (is_command_group(cmd) && !cmd_tokens.empty() && !cmd_tokens[0].starts_with("-")) {
            help.command.push_back(cmd_tokens[0]);
        }
        CliResult out;
        out.global = global;
        out.command = std::move(help);
        out.subcommand_path = "help";
        res.ok = true;
        res.value = std::move(out);
        return res;
    }

    std::string sub_path;
    std::string parse_err;
    CommandVariant variant;
    if (cmd == "run" || cmd == "init" || cmd == "add" || cmd == "remove" ||
        cmd == "sync" || cmd == "lock" || cmd == "export" || cmd == "tree" ||
        cmd == "version" || cmd == "format" || cmd == "audit" ||
        cmd == "build" || cmd == "publish" || cmd == "venv") {
        variant = detail::parse_project_command(cmd, cmd_tokens, global, env, parse_err, sub_path);
    } else if (cmd == "pip" || cmd == "tool") {
        variant = detail::parse_pip_tool_command(cmd, cmd_tokens, global, env, parse_err, sub_path);
    } else {
        variant = detail::parse_python_misc_command(cmd, cmd_tokens, global, env, parse_err, sub_path);
    }

    if (!parse_err.empty()) {
        res.error = parse_err;
        res.exit_code = 2;
        return res;
    }

    CliResult out;
    out.global = std::move(global);
    out.command = std::move(variant);
    out.subcommand_path = std::move(sub_path);
    res.ok = true;
    res.value = std::move(out);
    return res;
}

}  // namespace yv::cli
