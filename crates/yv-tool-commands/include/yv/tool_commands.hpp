#pragma once

// yv-tool-commands: команды `yv tool run|install|upgrade|list|uninstall|dir|update-shell` и `yvx`.
// Порт upstream crates/uv-tool-commands (0.14.0) на C++20.
// Пространство имён: yv::tool_cmd

#include "yv/cli.hpp"
#include "yv/command_support.hpp"

#include <filesystem>
#include <iosfwd>

namespace yv::tool_cmd {

yv::command_support::ExitStatus tool_run(
    const yv::cli::ToolRunArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus tool_install(
    const yv::cli::ToolInstallArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus tool_upgrade(
    const yv::cli::ToolUpgradeArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus tool_list(
    const yv::cli::ToolListArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus tool_uninstall(
    const yv::cli::ToolUninstallArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus tool_dir(
    const yv::cli::ToolDirArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus tool_update_shell(
    const yv::cli::ToolUpdateShellArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

/// Общий диспетчер подкоманд `yv tool ...`.
yv::command_support::ExitStatus run_tool_command(
    const yv::cli::ToolCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

} // namespace yv::tool_cmd
