#pragma once

// yv-tool: модель `uv-receipt.toml` и установленного инструмента (порт uv-tool 0.14.0).
// Пространство имён: yv::tool

#include "yv/tool/tool_entrypoint.hpp"

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace yv::tool {

/// Ошибка чтения или разбора `uv-receipt.toml`.
class ReceiptError : public std::runtime_error {
public:
    enum class Kind {
        Io,
        Parse,
        Serialize,
    };

    ReceiptError(Kind kind, const std::string& message)
        : std::runtime_error(message), kind_(kind) {}

    Kind kind() const noexcept { return kind_; }

private:
    Kind kind_;
};

/// Стратегия разрешения индексов при установке инструмента (паритет с uv-configuration).
enum class IndexStrategy {
    FirstIndex,
    UnsafeFirstMatch,
    UnsafeBestMatch,
};

/// Опции установки инструмента, сохраняемые в секции `[tool.options]` uv-receipt.toml.
struct ToolOptions {
    bool prerelease = false;
    bool no_build = false;
    bool no_binary = false;
    bool no_build_isolation = false;
    bool no_build_package = false;
    bool no_config = false;
    bool no_sources = false;
    bool all_extras = false;
    bool no_deps = false;
    bool reinstall = false;
    bool no_cache = false;
    bool compile_bytecode = false;
    bool offline = false;
    std::optional<std::string> index_url;
    std::optional<std::string> extra_index_url;
    std::optional<std::string> index_strategy;
    std::optional<std::string> resolution = std::nullopt;
    std::optional<std::string> python_preference = std::nullopt;

    bool is_default() const noexcept;
    bool operator==(const ToolOptions& other) const = default;
};

/// Конфигурация инструмента, сериализуемая в таблицу `[tool]` файла `uv-receipt.toml`.
struct ToolSpec {
    /// Требования (PEP 508), запрошенные пользователем при установке; первое — сам инструмент.
    std::vector<std::string> requirements;
    std::vector<std::string> constraints;
    std::vector<std::string> overrides;
    std::vector<std::string> excludes;
    std::vector<std::string> build_constraints;
    std::optional<std::string> python;
    std::vector<ToolEntrypoint> entrypoints;
    ToolOptions options;

    /// Создать новую спецификацию с сортировкой точек входа.
    static ToolSpec create(std::vector<std::string> requirements,
                           std::vector<std::string> constraints,
                           std::vector<std::string> overrides,
                           std::vector<std::string> excludes,
                           std::vector<std::string> build_constraints,
                           std::optional<std::string> python,
                           std::vector<ToolEntrypoint> entrypoints,
                           ToolOptions options = {});

    bool operator==(const ToolSpec& other) const = default;
};

/// Контейнер файла `uv-receipt.toml` с сырым исходным текстом.
struct ToolReceipt {
    ToolSpec tool;
    std::string raw;

    /// Разобрать `uv-receipt.toml` из строки TOML.
    static ToolReceipt from_string(std::string raw);

    /// Прочитать `uv-receipt.toml` с диска.
    static ToolReceipt from_path(const std::filesystem::path& path);

    /// Сериализовать в TOML-строку (паритет с `uv-tool/src/receipt.rs::to_toml`).
    std::string to_toml() const;

    /// Создать приёмник из `ToolSpec`.
    static ToolReceipt from_tool(ToolSpec spec);
};

/// Представление установленного инструмента в каталоге инструментов.
struct Tool {
    std::string name;
    std::filesystem::path environment_path;
    ToolReceipt receipt;
    std::vector<ToolEntrypoint> entrypoints;
    std::string python_version;

    /// Проверить валидность записи инструмента.
    bool is_valid() const noexcept;

    const std::vector<std::string>& requirements() const noexcept {
        return receipt.tool.requirements;
    }
    const std::optional<std::string>& python() const noexcept {
        return receipt.tool.python;
    }
    const ToolOptions& options() const noexcept {
        return receipt.tool.options;
    }
};

} // namespace yv::tool
