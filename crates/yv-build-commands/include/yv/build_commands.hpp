#pragma once

// yv-build-commands: команды `yv build` и `yv build-backend`.
// Порт upstream crates/uv-build-commands (0.14.0) на C++20.
// Пространство имён: yv::build_cmd

#include "yv/cli.hpp"
#include "yv/command_support.hpp"

#include <filesystem>
#include <iosfwd>

namespace yv::build_cmd {

/// Сборка исходного дистрибутива (`.tar.gz`) и/или wheel (`.whl`) (`yv build`).
yv::command_support::ExitStatus build(
    const yv::cli::BuildArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

/// Прямой запуск хуков PEP 517/660 нативного бэкенда `yv-build-backend` (`yv build-backend`).
yv::command_support::ExitStatus build_backend(
    const yv::cli::BuildBackendArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

} // namespace yv::build_cmd
