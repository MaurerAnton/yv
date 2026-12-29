#pragma once

// yv-publish-commands: команда `yv publish` (публикация wheel/sdist на Warehouse / PyPI).
// Порт upstream crates/uv-publish-commands (0.14.0) на C++20.
// Пространство имён: yv::publish_cmd

#include "yv/cli.hpp"
#include "yv/command_support.hpp"

#include <filesystem>
#include <iosfwd>

namespace yv::publish_cmd {

/// Выполнить публикацию дистрибутивов (`yv publish`).
yv::command_support::ExitStatus publish(
    const yv::cli::PublishArgs& args,
    const yv::cli::GlobalArgs& global,
    const std::filesystem::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err);

} // namespace yv::publish_cmd
