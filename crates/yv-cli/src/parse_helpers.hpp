#pragma once

#include "parse_internal.hpp"

#include <CLI/CLI.hpp>
#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace yv::cli::detail {

// Область видимости общих глобальных и профильных опций для подкоманды.
struct GlobalScope {
    GlobalArgs& global;
    GlobalBindings bindings;
    IndexArgs index;
    IndexBindings index_bindings;
    ResolverArgs resolver;
    ResolverBindings resolver_bindings;
    InstallerArgs installer;
    InstallerBindings installer_bindings;
    bool has_index = false;
    bool has_resolver = false;
    bool has_installer = false;

    explicit GlobalScope(GlobalArgs& g)
        : global(g), index(g.index), resolver(g.resolver), installer(g.installer) {}
};

inline void attach_globals(CLI::App& app, GlobalScope& scope) {
    add_global_options(app, scope.global, scope.bindings);
    if (scope.has_index) add_index_options(app, scope.index, scope.index_bindings);
    if (scope.has_resolver) add_resolver_options(app, scope.resolver, scope.resolver_bindings);
    if (scope.has_installer) add_installer_options(app, scope.installer, scope.installer_bindings);
}

inline bool finalize_all_bindings(GlobalScope& scope, std::string& error) {
    if (!finalize_global_bindings(scope.global, scope.bindings, error)) return false;
    if (scope.has_index && !finalize_index_bindings(scope.index, scope.index_bindings, error)) return false;
    if (scope.has_resolver && !finalize_resolver_bindings(scope.resolver, scope.resolver_bindings, error)) return false;
    if (scope.has_installer && !finalize_installer_bindings(scope.installer, scope.installer_bindings, error)) return false;
    if (scope.has_index) scope.global.index = scope.index;
    if (scope.has_resolver) scope.global.resolver = scope.resolver;
    if (scope.has_installer) scope.global.installer = scope.installer;
    return true;
}

inline bool run_parse(CLI::App& app,
                      const std::vector<std::string>& tokens,
                      GlobalScope& scope,
                      std::string& error) {
    // Повторяемые именованные опции (std::vector) должны принимать ровно 1 значение на флаг
    // (паритет с clap в uv), чтобы не поглощать следующие за ними позиционные аргументы.
    for (CLI::Option* opt : app.get_options()) {
        if (!opt->get_positional() && opt->get_expected_min() >= 1 &&
            (opt->get_expected_max() > 1 || opt->get_expected_max() < 0)) {
            opt->expected(1);
        }
    }
    try {
        // CLI11::App::parse(std::vector<std::string>&) ожидает токены в обратном порядке (pop_back).
        std::vector<std::string> mutable_tokens(tokens.rbegin(), tokens.rend());
        app.parse(mutable_tokens);
    } catch (const CLI::ParseError& e) {
        error = e.what();
        return false;
    }
    return finalize_all_bindings(scope, error);
}

// Извлечение параллельного вектор-списка значений для CLI11 без потери позиционных аргументов.
inline std::vector<std::string> copy_opt_vector(const std::vector<std::string>& src) {
    return src;
}

// Разбор перечислений по строковым опциям (чтобы не зависеть от CLI11-трансформеров для enum).
template <typename Enum, typename ParserFn>
inline bool apply_enum_option(const std::string& raw,
                              std::optional<Enum>& out,
                              std::string_view opt_name,
                              ParserFn&& parse_fn,
                              std::string& error) {
    if (raw.empty()) return true;
    auto parsed = parse_fn(raw);
    if (!parsed) {
        error = "invalid value '" + raw + "' for '" + std::string(opt_name) + "'";
        return false;
    }
    out = *parsed;
    return true;
}

template <typename Enum, typename ParserFn>
inline bool apply_enum_option(const std::string& raw,
                              Enum& out,
                              std::string_view opt_name,
                              ParserFn&& parse_fn,
                              std::string& error) {
    if (raw.empty()) return true;
    auto parsed = parse_fn(raw);
    if (!parsed) {
        error = "invalid value '" + raw + "' for '" + std::string(opt_name) + "'";
        return false;
    }
    out = *parsed;
    return true;
}

// Разбор `run` / `tool run`: отделяем опции от запускаемой команды и её аргументов.
inline bool parse_with_command_tail(CLI::App& app,
                                    const std::vector<std::string>& tokens,
                                    GlobalScope& scope,
                                    std::vector<std::string>& command,
                                    std::vector<std::string>& passthrough,
                                    std::string& error) {
    const auto is_value_flag = [](const std::string& t) {
        return t == "--with" || t == "--with-editable" || t == "--with-requirements" ||
               t == "--python" || t == "-p" || t == "--extra" || t == "--group" ||
               t == "--env-file" || t == "--index" || t == "--default-index" ||
               t == "-i" || t == "--index-url" || t == "--extra-index-url" ||
               t == "-f" || t == "--find-links" || t == "--color" || t == "--config-file" ||
               t == "--cache-dir" || t == "-C" || t == "--directory" || t == "--project" ||
               t == "--python-preference" || t == "--python-downloads" || t == "--from" ||
               t == "--link-mode" || t == "--resolution" || t == "--prerelease" ||
               t == "--fork-strategy" || t == "--exclude-newer" || t == "--torch-backend" ||
               t == "--index-strategy" || t == "--keyring-provider" ||
               t == "-c" || t == "--constraint" || t == "--override" ||
               t == "-b" || t == "--build-constraint" || t == "--config-setting" ||
               t == "--reinstall-package" || t == "--upgrade-package" ||
               t == "--preview-features" || t == "--allow-insecure-host";
    };

    std::vector<std::string> opt_tokens;
    std::size_t i = 0;
    bool saw_double_dash = false;
    while (i < tokens.size()) {
        const std::string& tok = tokens[i];
        if (tok == "--") {
            saw_double_dash = true;
            ++i;
            break;
        }
        if (tok.starts_with("-") && tok != "-") {
            opt_tokens.push_back(tok);
            if (tok.find('=') == std::string::npos && is_value_flag(tok) && i + 1 < tokens.size()) {
                opt_tokens.push_back(tokens[++i]);
            }
            ++i;
            continue;
        }
        break;
    }

    if (!run_parse(app, opt_tokens, scope, error)) {
        return false;
    }

    if (i < tokens.size()) {
        command.push_back(tokens[i]);
        ++i;
    }
    (void)saw_double_dash;
    while (i < tokens.size()) {
        passthrough.push_back(tokens[i]);
        ++i;
    }
    return true;
}

// Настройка общей опции -q/-v и прочих глобальных опций для простых команд
// (pip list, tool list, python list, cache, auth и т.д.).
inline void attach_minimal_globals(CLI::App& app, GlobalScope& scope) {
    add_global_options(app, scope.global, scope.bindings);
}

}  // namespace yv::cli::detail
