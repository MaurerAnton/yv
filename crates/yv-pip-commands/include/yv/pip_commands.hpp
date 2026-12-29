#pragma once

// yv-pip-commands: полный набор pip-совместимых команд `yv pip ...`
// (compile, sync, install, uninstall, freeze, list, show, tree, check, debug, latest).
// Порт upstream crates/uv-pip-commands (0.14.0) на C++20.
// Пространство имён: yv::pip_cmd

#include "yv/cli.hpp"
#include "yv/command_support.hpp"

#include <filesystem>
#include <iosfwd>

namespace yv::pip_cmd {

yv::command_support::ExitStatus pip_compile(
    const yv::cli::PipCompileArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus pip_sync(
    const yv::cli::PipSyncArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus pip_install(
    const yv::cli::PipInstallArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus pip_uninstall(
    const yv::cli::PipUninstallArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus pip_freeze(
    const yv::cli::PipFreezeArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus pip_list(
    const yv::cli::PipListArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus pip_show(
    const yv::cli::PipShowArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus pip_tree(
    const yv::cli::PipTreeArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus pip_check(
    const yv::cli::PipCheckArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus pip_debug(
    const yv::cli::PipDebugArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus pip_latest(
    const yv::cli::PipLatestArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

/// Общий диспетчер подкоманд `yv pip ...`.
yv::command_support::ExitStatus run_pip_command(
    const yv::cli::PipCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

} // namespace yv::pip_cmd
