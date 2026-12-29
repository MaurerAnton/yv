#pragma once

// yv-tool: точка входа инструмента (порт uv-tool 0.14.0, ToolEntrypoint).
// Пространство имён: yv::tool

#include <compare>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace yv::tool {

/// Описание одной консольной/графической точки входа установленного инструмента.
struct ToolEntrypoint {
    std::string name;
    std::filesystem::path install_path;
    std::optional<std::string> from;

    ToolEntrypoint() = default;
    ToolEntrypoint(std::string name_, std::filesystem::path install_path_,
                   std::optional<std::string> from_ = std::nullopt);

    /// Создать точку входа с очисткой суффикса исполняемого файла (.exe на Windows).
    static ToolEntrypoint create(std::string_view name,
                                 std::filesystem::path install_path,
                                 std::string from);

    /// Строковое представление: "name (install_path)" (паритет с Display в апстриме).
    std::string to_string() const;

    /// Упрощённое отображение пути для сообщений и TOML.
    std::string display_path() const;

    auto operator<=>(const ToolEntrypoint& other) const = default;
    bool operator==(const ToolEntrypoint& other) const = default;
};

} // namespace yv::tool
