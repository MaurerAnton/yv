#pragma once

// yv-python-commands: команды `yv python list|install|find|pin|dir|uninstall|upgrade|update-shell`.
// Порт upstream crates/uv-python-commands (0.14.0) на C++20.
// Пространство имён: yv::python_cmd

#include "yv/cli.hpp"
#include "yv/command_support.hpp"

#include <filesystem>
#include <iosfwd>

namespace yv::python_cmd {

yv::command_support::ExitStatus python_list(
    const yv::cli::PythonListArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus python_install(
    const yv::cli::PythonInstallArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus python_find(
    const yv::cli::PythonFindArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus python_pin(
    const yv::cli::PythonPinArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus python_dir(
    const yv::cli::PythonCacheDirArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus python_uninstall(
    const yv::cli::PythonUninstallArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus python_upgrade(
    const yv::cli::PythonUpgradeArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus python_update_shell(
    const yv::cli::PythonUpdateShellArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

/// Общий диспетчер подкоманд `yv python ...`.
yv::command_support::ExitStatus run_python_command(
    const yv::cli::PythonCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

} // namespace yv::python_cmd
