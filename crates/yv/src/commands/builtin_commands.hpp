#pragma once

// Встроенные команды верхнего уровня бинарника `yv`:
// `venv`, `cache`, `auth`, `self`, `generate-shell-completion`, `help`.

#include "yv/cli.hpp"
#include "yv/command_support.hpp"

#include <filesystem>
#include <iosfwd>

namespace yv::app {

yv::command_support::ExitStatus run_venv(
    const yv::cli::VenvArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus run_cache_command(
    const yv::cli::CacheCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus run_auth_command(
    const yv::cli::AuthCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus run_self_command(
    const yv::cli::SelfCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus run_generate_shell_completion(
    const yv::cli::GenerateShellCompletionArgs& args,
    std::ostream& out,
    std::ostream& err);

yv::command_support::ExitStatus run_help(
    const yv::cli::HelpArgs& args,
    std::ostream& out);

} // namespace yv::app
