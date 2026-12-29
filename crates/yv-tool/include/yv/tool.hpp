#pragma once

// yv-tool: зонтичный заголовок порта uv-tool 0.14.0 (C++20).
// Пространство имён: yv::tool

#include "yv/tool/tool_entrypoint.hpp"
#include "yv/tool/tool_receipt.hpp"
#include "yv/tool/installed_tools.hpp"
#include "yv/tool/shell_path.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace yv::tool {

/// Запись об установленном инструменте (совместимость с прежним API).
struct ToolEntry {
    std::string name;
    std::string package;
    std::string version;
    std::string entry_point;
    std::string install_path;
};

/// Путь к каталогу инструментов по умолчанию (совместимость с прежним API).
std::filesystem::path tools_dir();

/// Список установленных инструментов в формате прежнего API.
std::vector<ToolEntry> list_installed();

/// Установить инструмент (прежняя сигнатура).
bool install(const std::string& package);

/// Удалить инструмент (прежняя сигнатура).
bool uninstall(const std::string& package);

} // namespace yv::tool
