#pragma once

// yv-tool: исполняемые файлы инструментов и обновление PATH оболочки (порт uv-tool).
// Пространство имён: yv::tool

#include "yv/shell.hpp"
#include "yv/tool/tool_receipt.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace yv::tool {

/// Описание установленного исполняемого файла инструмента в каталоге bin.
struct ToolExecutable {
    std::string name;
    std::filesystem::path executable_path;
    std::filesystem::path source_path;
    std::optional<std::string> from;

    bool operator==(const ToolExecutable& other) const = default;
};

/// Каталог исполняемых файлов инструментов (UV_TOOL_BIN_DIR / user_executable_directory).
std::filesystem::path tool_executable_dir();

/// Сформировать список исполняемых файлов для набора инструментов в указанном каталоге bin_dir.
std::vector<ToolExecutable> list_tool_executables(const std::vector<Tool>& tools,
                                                  const std::filesystem::path& bin_dir);

/// Результат обновления PATH в конфигурации оболочки.
struct ShellPathUpdateResult {
    yv::shell::ConfigurationUpdate update{yv::shell::ConfigurationUpdate::Unchanged};
    std::vector<std::filesystem::path> modified_files;
    std::optional<std::string> command;
    std::optional<yv::shell::Shell> shell;
};

/// Добавить `bin_dir` в PATH конфигурации текущей (или указанной) оболочки через `yv::shell`.
ShellPathUpdateResult update_shell_path(
    const std::filesystem::path& bin_dir,
    std::optional<yv::shell::Shell> shell_override = std::nullopt);

} // namespace yv::tool
