// Встроенные команды `yv self`, `yv generate-shell-completion`, `yv help`.

#include "builtin_commands.hpp"

#include "yv/bin_install.hpp"
#include "yv/cache.hpp"
#include "yv/version.hpp"

#include <ostream>
#include <string>

namespace yv::app {

namespace fs = std::filesystem;

yv::command_support::ExitStatus run_self_command(
    const yv::cli::SelfCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const fs::path& /*cwd*/,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    return std::visit(
        [&](const auto& sub) -> yv::command_support::ExitStatus {
            using T = std::decay_t<decltype(sub)>;
            if constexpr (std::is_same_v<T, yv::cli::SelfVersionArgs>) {
                out << "yv " << yv::VersionInfo::current().to_string() << "\n";
                return yv::command_support::ExitStatus::Success;
            } else {
                // SelfUpdateArgs
                if (global.offline) {
                    err << "error: Cannot check for updates in offline mode\n";
                    return yv::command_support::ExitStatus::Failure;
                }
                const std::string target_ver =
                    !sub.version.empty() ? sub.version[0] : std::string(yv::version());
                if (sub.dry_run) {
                    if (printer.stderr_enabled()) {
                        err << "Would check for yv release `" << target_ver
                            << "` (current: " << yv::version() << ")\n";
                    }
                    return yv::command_support::ExitStatus::Success;
                }
                if (printer.stderr_enabled()) {
                    err << "yv " << yv::version() << " is up to date\n";
                }
                return yv::command_support::ExitStatus::Success;
            }
        },
        cmd);
}

yv::command_support::ExitStatus run_generate_shell_completion(
    const yv::cli::GenerateShellCompletionArgs& args,
    std::ostream& out,
    std::ostream& err) {
    try {
        out << yv::cli::generate_shell_completion(args.shell);
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

yv::command_support::ExitStatus run_help(
    const yv::cli::HelpArgs& args,
    std::ostream& out) {
    if (!args.command.empty()) {
        const std::string& topic = args.command[0];
        if (topic == "pip") {
            out << "Manage Python packages with a pip-compatible interface\n\n"
                << "Usage: yv pip <COMMAND>\n\n"
                << "Commands:\n"
                << "  compile    Compile a `requirements.in` file to a `requirements.txt` file\n"
                << "  sync       Sync an environment with a `requirements.txt` file\n"
                << "  install    Install packages into an environment\n"
                << "  uninstall  Uninstall packages from an environment\n"
                << "  freeze     List, in requirements format, packages installed in an environment\n"
                << "  list       List, in tabular format, packages installed in an environment\n"
                << "  show       Show information about one or more installed packages\n"
                << "  tree       Display the dependency tree for an environment\n"
                << "  check      Verify installed packages have compatible dependencies\n"
                << "  latest     Show the latest available versions of installed packages\n"
                << "  debug      Display debug information\n";
            return yv::command_support::ExitStatus::Success;
        }
        if (topic == "tool") {
            out << "Run and install commands provided by Python packages\n\n"
                << "Usage: yv tool <COMMAND>\n\n"
                << "Commands:\n"
                << "  run           Run a command provided by a Python package\n"
                << "  install       Install commands provided by a Python package\n"
                << "  upgrade       Upgrade installed tools\n"
                << "  list          List installed tools\n"
                << "  uninstall     Uninstall a tool\n"
                << "  dir           Show the path to the yv tools directory\n"
                << "  update-shell  Ensure that the tool executable directory is on the `PATH`\n";
            return yv::command_support::ExitStatus::Success;
        }
        if (topic == "python") {
            out << "Manage Python versions and installations\n\n"
                << "Usage: yv python <COMMAND>\n\n"
                << "Commands:\n"
                << "  list          List the available Python installations\n"
                << "  install       Download and install Python versions\n"
                << "  find          Search for a Python installation\n"
                << "  pin           Pin to a specific Python version\n"
                << "  dir           Show the yv Python installation directory\n"
                << "  uninstall     Uninstall Python versions\n"
                << "  upgrade       Upgrade installed Python versions\n"
                << "  update-shell  Ensure that the Python executable directory is on the `PATH`\n";
            return yv::command_support::ExitStatus::Success;
        }
        if (topic == "cache") {
            out << "Manage yv's cache\n\n"
                << "Usage: yv cache <COMMAND>\n\n"
                << "Commands:\n"
                << "  clean  Clear the cache, removing all entries or those linked to specific packages\n"
                << "  prune  Prune all unreachable objects from the cache\n"
                << "  dir    Show the path to the yv cache directory\n"
                << "  size   Show the size of the yv cache directory\n";
            return yv::command_support::ExitStatus::Success;
        }
        if (topic == "auth") {
            out << "Manage authentication\n\n"
                << "Usage: yv auth <COMMAND>\n\n"
                << "Commands:\n"
                << "  login   Login to a service\n"
                << "  logout  Logout of a service\n"
                << "  token   Show the authentication token for a service\n"
                << "  dir     Show the path to the yv credentials directory\n";
            return yv::command_support::ExitStatus::Success;
        }
        if (topic == "workspace") {
            out << "Inspect workspace metadata\n\n"
                << "Usage: yv workspace <COMMAND>\n\n"
                << "Commands:\n"
                << "  dir       Show the path to the workspace root directory\n"
                << "  list      List the members of the workspace\n"
                << "  metadata  View metadata about the current workspace\n";
            return yv::command_support::ExitStatus::Success;
        }
    }

    out << "An extremely fast Python package and project manager (C++20 port of uv).\n\n"
        << "Usage: yv [OPTIONS] <COMMAND>\n\n"
        << "Commands:\n"
        << "  run                        Run a command or script\n"
        << "  init                       Create a new project\n"
        << "  add                        Add dependencies to the project\n"
        << "  remove                     Remove dependencies from the project\n"
        << "  version                    Read or update the project's version\n"
        << "  sync                       Update the project's environment\n"
        << "  lock                       Update the project's lockfile\n"
        << "  export                     Export the project's lockfile to an alternate format\n"
        << "  tree                       Display the project's dependency tree\n"
        << "  audit                      Audit dependencies for known vulnerabilities\n"
        << "  format                     Format Python code in the project\n"
        << "  tool                       Run and install commands provided by Python packages\n"
        << "  python                     Manage Python versions and installations\n"
        << "  pip                        Manage Python packages with a pip-compatible interface\n"
        << "  venv                       Create a virtual environment\n"
        << "  build                      Build Python packages into source distributions and wheels\n"
        << "  publish                    Upload distributions to an index\n"
        << "  workspace                  Inspect workspace metadata\n"
        << "  cache                      Manage yv's cache\n"
        << "  auth                       Manage authentication\n"
        << "  self                       Manage the yv executable\n"
        << "  generate-shell-completion  Generate shell completion\n"
        << "  help                       Display documentation for a command\n\n"
        << "Options:\n"
        << "  -q, --quiet                Use quiet output\n"
        << "  -v, --verbose              Use verbose output\n"
        << "  -C, --directory <DIR>      Change to the given directory prior to running\n"
        << "      --project <DIR>        Run the command within the given project directory\n"
        << "      --cache-dir <DIR>      Path to the cache directory\n"
        << "      --no-cache             Avoid reading from or writing to the cache\n"
        << "      --offline              Disable network access\n"
        << "  -V, --version              Display the yv version\n"
        << "  -h, --help                 Display the concise help for this command\n";
    return yv::command_support::ExitStatus::Success;
}

} // namespace yv::app
