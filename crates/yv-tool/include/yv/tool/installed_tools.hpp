#pragma once

// yv-tool: управление каталогом установленных инструментов (порт uv-tool/src/lib.rs).
// Пространство имён: yv::tool

#include "yv/fs.hpp"
#include "yv/normalize.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/tool/tool_receipt.hpp"
#include "yv/virtualenv.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace yv::tool {

/// Результат установки точек входа в каталог bin_dir.
struct EntrypointInstallResult {
    std::vector<std::filesystem::path> installed;
    std::vector<std::string> conflicts;
    std::vector<std::string> errors;

    bool ok() const noexcept { return conflicts.empty() && errors.empty(); }
};

/// Коллекция управляемых инструментов в корневом каталоге `root`.
class InstalledTools {
public:
    InstalledTools() = default;
    explicit InstalledTools(std::filesystem::path root) : root_(std::move(root)) {}

    /// Создать из явного корневого пути.
    static InstalledTools from_path(std::filesystem::path root);

    /// Создать из настроек окружения:
    /// 1. `UV_TOOL_DIR` (если задан и не пуст);
    /// 2. `StateStore::from_settings().bucket(StateBucket::Tools)`.
    static InstalledTools from_settings();

    /// Инициализировать каталог инструментов (создать корень и `.gitignore`).
    InstalledTools init() const;

    /// Корневой каталог инструментов.
    const std::filesystem::path& root() const noexcept { return root_; }

    /// Каталог конкретного инструмента: `root / name`.
    std::filesystem::path tool_dir(const yv::PackageName& name) const;

    /// Каталог исполняемых файлов инструментов (UV_TOOL_BIN_DIR / user_executable_directory).
    std::filesystem::path bin_dir() const;

    /// Список всех установленных инструментов (имя -> Tool или текст ошибки).
    std::vector<std::pair<yv::PackageName, std::variant<Tool, std::string>>> tools() const;

    /// Удобный список валидных инструментов.
    std::vector<Tool> list_tools() const;

    /// Получить инструмент по имени (std::nullopt, если не установлен; исключение при битом receipt).
    std::optional<Tool> get_tool(const yv::PackageName& name) const;

    /// Получить receipt по имени (std::nullopt, если файл отсутствует).
    std::optional<ToolReceipt> get_tool_receipt(const yv::PackageName& name) const;

    /// Захватить эксклюзивную блокировку каталога инструментов (`.lock`).
    yv::fs_util::LockedFile lock() const;

    /// Создать (пересоздав существующее) виртуальное окружение инструмента.
    yv::virtualenv::VirtualEnvironment create_environment(
        const yv::PackageName& name,
        const yv::python::Interpreter& interpreter) const;

    /// Записать `uv-receipt.toml` атомарно.
    void add_tool_receipt(const yv::PackageName& name, const ToolReceipt& receipt) const;
    void add_tool_receipt(const yv::PackageName& name, const ToolSpec& spec) const;

    /// Удалить окружение инструмента (без удаления точек входа).
    void remove_environment(const yv::PackageName& name) const;

    /// Установить точки входа в `bin_dir` (симлинки; при конфликте вернуть конфликты или
    /// перезаписать при `force == true`).
    EntrypointInstallResult install_entrypoints(
        const std::string& tool_env,
        const std::filesystem::path& bin_dir,
        const std::vector<ToolEntrypoint>& entrypoints,
        bool force = false) const;

    /// Удалить установленные точки входа (только если они указывают на данный инструмент).
    std::vector<std::string> remove_entrypoints(
        const std::vector<ToolEntrypoint>& entrypoints) const;

private:
    std::filesystem::path root_;
    // Запомненные каталоги bin_dir, в которые устанавливались симлинки точек входа.
    mutable std::vector<std::filesystem::path> known_bin_dirs_;
};

} // namespace yv::tool
