// Реализация ToolExecutable и update_shell_path (порт uv-tool + uv-shell).
#include "yv/tool/shell_path.hpp"

#include "yv/dirs.hpp"
#include "yv/shell.hpp"
#include "yv/static.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <system_error>

namespace yv::tool {
namespace {

std::optional<std::string> get_env_non_empty(std::string_view name) {
    const char* val = std::getenv(std::string(name).c_str());
    if (!val || val[0] == '\0') return std::nullopt;
    return std::string(val);
}

} // namespace

std::filesystem::path tool_executable_dir() {
    if (auto dir = get_env_non_empty(yv::statics::EnvVars::UV_TOOL_BIN_DIR)) {
        return std::filesystem::path(*dir);
    }
    if (auto dir = yv::dirs::user_executable_directory(
            std::string(yv::statics::EnvVars::UV_TOOL_BIN_DIR))) {
        return *dir;
    }
    auto home = yv::dirs::home();
    if (!home.empty()) {
        return home / ".local" / "bin";
    }
    return std::filesystem::path("bin");
}

std::vector<ToolExecutable> list_tool_executables(const std::vector<Tool>& tools,
                                                  const std::filesystem::path& bin_dir) {
    std::vector<ToolExecutable> result;
    for (const auto& tool : tools) {
        for (const auto& ep : tool.entrypoints) {
            ToolExecutable exe;
            exe.name = ep.name;
            exe.executable_path = bin_dir / ep.name;
            exe.source_path = ep.install_path;
            exe.from = ep.from;
            result.push_back(std::move(exe));
        }
    }
    std::sort(result.begin(), result.end(),
              [](const ToolExecutable& a, const ToolExecutable& b) {
                  return a.name < b.name;
              });
    return result;
}

ShellPathUpdateResult update_shell_path(const std::filesystem::path& bin_dir,
                                        std::optional<yv::shell::Shell> shell_override) {
    ShellPathUpdateResult res;
    auto shell = shell_override ? shell_override : yv::shell::ShellMethods::from_env();
    if (!shell) {
        return res;
    }
    res.shell = *shell;

    // Команда добавления bin_dir в PATH через yv::shell.
    auto cmd = yv::shell::ShellMethods::prepend_path(*shell, bin_dir);
    if (!cmd || cmd->empty()) {
        return res;
    }
    res.command = *cmd;

    const auto config_files = yv::shell::ShellMethods::configuration_files(*shell);
    for (const auto& cfg : config_files) {
        auto status = yv::shell::update_configuration_file(cfg, *cmd);
        res.modified_files.push_back(cfg);
        if (status == yv::shell::ConfigurationUpdate::Updated) {
            res.update = yv::shell::ConfigurationUpdate::Updated;
        } else if (status == yv::shell::ConfigurationUpdate::Created &&
                   res.update == yv::shell::ConfigurationUpdate::Unchanged) {
            res.update = yv::shell::ConfigurationUpdate::Created;
        }
    }
    return res;
}

} // namespace yv::tool
