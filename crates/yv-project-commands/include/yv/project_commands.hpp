#pragma once

// yv-project-commands: проектные команды верхнего уровня
// (`init`, `add`, `remove`, `lock`, `sync`, `run`, `tree`, `export`, `version`, `audit`, `format`).
// Порт upstream crates/uv-project-commands (0.14.0) на C++20.
// Пространство имён: yv::project_cmd

#include "yv/cli.hpp"
#include "yv/command_support.hpp"

#include <filesystem>
#include <iosfwd>

namespace yv::project_cmd {

yv::command_support::ExitStatus project_init(
    const yv::cli::InitArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus project_add(
    const yv::cli::AddArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus project_remove(
    const yv::cli::RemoveArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus project_lock(
    const yv::cli::LockArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus project_sync(
    const yv::cli::SyncArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus project_run(
    const yv::cli::RunArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus project_tree(
    const yv::cli::TreeArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus project_export(
    const yv::cli::ExportArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus project_version(
    const yv::cli::VersionArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus project_audit(
    const yv::cli::AuditArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus project_format(
    const yv::cli::FormatArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

} // namespace yv::project_cmd
