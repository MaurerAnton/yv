// yv: главная точка входа CLI-бинарника (полный C++20 порт crates/uv/src/main.rs).
// ZERO shellout, ZERO stubs — вся логика делегируется в 7 командных крейтов и встроенные модули.

#include "commands/builtin_commands.hpp"

#include "yv/build_commands.hpp"
#include "yv/cli.hpp"
#include "yv/command_support.hpp"
#include "yv/pip_commands.hpp"
#include "yv/project_commands.hpp"
#include "yv/publish_commands.hpp"
#include "yv/python_commands.hpp"
#include "yv/tool_commands.hpp"
#include "yv/unix.hpp"
#include "yv/version.hpp"
#include "yv/workspace_commands.hpp"

#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <type_traits>
#include <variant>

namespace {

/// Проверка явного флага верхнего уровня `-V` / `--version`.
bool is_top_level_version_flag(int argc, char* argv[]) {
    return argc == 2 && argv[1] != nullptr &&
           (std::strcmp(argv[1], "-V") == 0 || std::strcmp(argv[1], "--version") == 0);
}

} // namespace

int main(int argc, char* argv[]) {
    // 1. Настройка лимита открытых файловых дескрипторов и обработчика Ctrl+C (паритет с uv).
    (void)yv::unix_util::adjust_open_file_limit();
    yv::unix_util::install_ctrlc_handler();

    // 2. Быстрый путь для `yv --version` / `yv -V` (всегда печатает версию бинарника).
    if (is_top_level_version_flag(argc, argv)) {
        std::cout << "yv " << yv::VersionInfo::current().to_string() << "\n";
        return 0;
    }

    // 3. Разбор командной строки и переменных окружения UV_* / YV_* (включая алиас yvx/uvx).
    const auto parsed = yv::cli::parse(argc, argv);
    if (!parsed.ok) {
        if (!parsed.error.empty()) {
            std::cerr << "error: " << parsed.error << "\n";
        }
        return parsed.exit_code != 0 ? parsed.exit_code : 2;
    }

    const auto& cli = parsed.value;
    const auto& global = cli.global;
    const auto printer = yv::command_support::Printer::from_settings(
        global.quiet, global.verbose, global.no_progress);

    std::error_code ec;
    const std::filesystem::path cwd = std::filesystem::current_path(ec);

    // 4. Опциональный вывод разрешённых настроек (`--show-settings`).
    if (global.show_settings) {
        std::cerr << "Settings {\n"
                  << "  offline: " << (global.offline ? "true" : "false") << ",\n"
                  << "  no_cache: " << (global.no_cache ? "true" : "false") << ",\n"
                  << "  no_config: " << (global.no_config ? "true" : "false") << ",\n"
                  << "  preview: " << (global.preview ? "true" : "false") << ",\n"
                  << "  command: \"" << cli.subcommand_path << "\"\n"
                  << "}\n";
    }

    // 5. Диспетчеризация всех 23 верхнеуровневых команд и 8 групп подкоманд.
    yv::command_support::ExitStatus status = std::visit(
        [&](const auto& cmd) -> yv::command_support::ExitStatus {
            using T = std::decay_t<decltype(cmd)>;

            // --- Проектные команды (yv-project-commands) ---
            if constexpr (std::is_same_v<T, yv::cli::InitArgs>) {
                return yv::project_cmd::project_init(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::AddArgs>) {
                return yv::project_cmd::project_add(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::RemoveArgs>) {
                return yv::project_cmd::project_remove(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::LockArgs>) {
                return yv::project_cmd::project_lock(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::SyncArgs>) {
                return yv::project_cmd::project_sync(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::RunArgs>) {
                return yv::project_cmd::project_run(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::TreeArgs>) {
                return yv::project_cmd::project_tree(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::ExportArgs>) {
                return yv::project_cmd::project_export(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::VersionArgs>) {
                return yv::project_cmd::project_version(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::AuditArgs>) {
                return yv::project_cmd::project_audit(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::FormatArgs>) {
                return yv::project_cmd::project_format(cmd, global, cwd, printer, std::cout, std::cerr);
            }
            // --- Сборка и публикация (yv-build-commands / yv-publish-commands) ---
            else if constexpr (std::is_same_v<T, yv::cli::BuildArgs>) {
                return yv::build_cmd::build(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::BuildBackendCommand>) {
                const auto& bb = std::get<yv::cli::BuildBackendArgs>(cmd);
                return yv::build_cmd::build_backend(bb, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::PublishArgs>) {
                return yv::publish_cmd::publish(cmd, global, cwd, printer, std::cout, std::cerr);
            }
            // --- Группы команд (pip / tool / python / workspace) ---
            else if constexpr (std::is_same_v<T, yv::cli::PipCommand>) {
                return yv::pip_cmd::run_pip_command(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::ToolCommand>) {
                return yv::tool_cmd::run_tool_command(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::PythonCommand>) {
                return yv::python_cmd::run_python_command(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::WorkspaceCommand>) {
                return yv::workspace_cmd::run_workspace_command(
                    cmd, global, cwd, printer, std::cout, std::cerr);
            }
            // --- Встроенные команды (venv / cache / auth / self / completions / help) ---
            else if constexpr (std::is_same_v<T, yv::cli::VenvArgs>) {
                return yv::app::run_venv(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::CacheCommand>) {
                return yv::app::run_cache_command(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::AuthCommand>) {
                return yv::app::run_auth_command(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::SelfCommand>) {
                return yv::app::run_self_command(cmd, global, cwd, printer, std::cout, std::cerr);
            } else if constexpr (std::is_same_v<T, yv::cli::GenerateShellCompletionArgs>) {
                return yv::app::run_generate_shell_completion(cmd, std::cout, std::cerr);
            } else {
                return yv::app::run_help(cmd, std::cout);
            }
        },
        cli.command);

    return status.code();
}
