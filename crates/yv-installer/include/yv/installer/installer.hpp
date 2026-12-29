#pragma once

// yv-installer/installer.hpp: параллельная установка и удаление дистрибутивов,
// а также быстрая компиляция байткода (.pyc) через безопасный run_subprocess.
// Паритет с uv-installer/src/installer.rs и compile.rs.
// Примечание: запуск внешних процессов выполняется исключительно через
// yv::unix_util::run_subprocess (без шелл-вызовов).
// Пространство имён: yv::installer

#include "yv/configuration.hpp"
#include "yv/distribution_types.hpp"
#include "yv/install_wheel.hpp"
#include "yv/installer/plan.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::installer {

// ============================================================================
// Прогресс и отчёт о выполнении установки
// ============================================================================

enum class InstallEventKind : std::uint8_t {
    Installing,
    Installed,
    Uninstalling,
    Uninstalled,
    Failed,
};

struct InstallEvent {
    InstallEventKind kind{InstallEventKind::Installing};
    std::string package_name;
    std::string version;
    std::string message;
};

using ProgressCallback = std::function<void(const InstallEvent&)>;

struct InstallReport {
    std::size_t installed_count{0};
    std::size_t uninstalled_count{0};
    std::size_t failed_count{0};
    std::vector<std::string> errors;

    bool ok() const noexcept { return failed_count == 0 && errors.empty(); }
};

// ============================================================================
// Конфигурация установщика
// ============================================================================

struct InstallConfig {
    yv::install::LinkMode link_mode{yv::install::LinkMode::Clone};
    bool generate_scripts{true};
    bool compile_bytecode{false};
    bool uninstall_before_install{true};
    std::string installer_name{"yv"};
    std::size_t num_threads{0}; // 0 = автоопределение
    int compile_timeout_ms{60000};
    ProgressCallback progress;
};

// ============================================================================
// Результат компиляции байткода
// ============================================================================

struct CompileResult {
    bool ok{false};
    int exit_code{-1};
    std::size_t compiled_files{0};
    std::string stdout_str;
    std::string stderr_str;

    bool succeeded() const noexcept { return ok; }
};

/// Скомпилировать все .py файлы в `root_dir` в байткод (.pyc) через
/// `[python_exe, "-m", "compileall", "-q", root_dir]` (без шелл-запуска).
CompileResult compile_tree(const std::filesystem::path& python_exe,
                           const std::filesystem::path& root_dir,
                           int timeout_ms = 60000);

/// Упрощённая проверка успешности компиляции дерева.
bool compile_tree_ok(const std::filesystem::path& python_exe,
                     const std::filesystem::path& root_dir,
                     int timeout_ms = 60000);

// ============================================================================
// Installer — параллельный установщик и удалятор дистрибутивов
// ============================================================================

class Installer {
public:
    explicit Installer(yv::install::Layout layout, InstallConfig config = {});

    /// Вернуть копию конфигурации / обновить обработчик прогресса.
    const InstallConfig& config() const noexcept { return config_; }
    const yv::install::Layout& layout() const noexcept { return layout_; }
    void set_progress(ProgressCallback cb) { config_.progress = std::move(cb); }

    /// Параллельно установить набор закэшированных дистрибутивов (CachedDist).
    InstallReport install(const std::vector<yv::dist::CachedDist>& distributions);

    /// Параллельно удалить набор установленных дистрибутивов (InstalledDist).
    InstallReport uninstall(const std::vector<yv::dist::InstalledDist>& distributions);

    /// Выполнить полный план: удалить reinstalls и extraneous, установить cached.
    InstallReport execute(const Plan& plan);

    /// Установить один wheel-архив или распакованный каталог (convenience-обёртка).
    InstallReport install_wheel_file(const std::filesystem::path& wheel_path,
                                     const std::string& dist_name = "",
                                     const std::string& version = "");

    /// Удалить один установленный дистрибутив по имени из site-packages (convenience-обёртка).
    InstallReport uninstall_package(const std::string& dist_name);

private:
    yv::dist::CachedDist cached_from_wheel_path(const std::filesystem::path& wheel_path,
                                                const std::string& dist_name,
                                                const std::string& version) const;
    void emit_progress(InstallEventKind kind,
                       const std::string& name,
                       const std::string& version,
                       const std::string& message = "") const;

    yv::install::Layout layout_;
    InstallConfig config_;
};

} // namespace yv::installer
