#pragma once

// yv-workspace-commands: команды `yv workspace dir|list|metadata`.
// Порт upstream crates/uv-workspace-commands (0.14.0) на C++20.
// Пространство имён: yv::workspace_cmd

#include "yv/cli.hpp"
#include "yv/command_support.hpp"

#include <filesystem>
#include <iosfwd>

namespace yv::workspace_cmd {

/// Показать корневой каталог текущего воркспейса (`yv workspace dir`).
yv::command_support::ExitStatus workspace_dir(
    const yv::cli::WorkspaceDirArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

/// Вывести список всех участников воркспейса (`yv workspace list`).
yv::command_support::ExitStatus workspace_list(
    const yv::cli::WorkspaceListArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

/// Вывести JSON-метаданные воркспейса (`yv workspace metadata`).
yv::command_support::ExitStatus workspace_metadata(
    const yv::cli::WorkspaceMetadataArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

/// Общий диспетчер подкоманд `yv workspace ...`.
yv::command_support::ExitStatus run_workspace_command(
    const yv::cli::WorkspaceCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

} // namespace yv::workspace_cmd
