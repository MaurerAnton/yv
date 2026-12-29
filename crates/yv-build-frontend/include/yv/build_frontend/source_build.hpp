#pragma once

// yv-build-frontend/source_build.hpp: SourceBuild — полный PEP 517 / PEP 518 / PEP 660
// фронтенд сборки с нативным C++ быстрым путём для `uv_build` / `yv_build`
// и изолированным Python-запуском для произвольных бэкендов (setuptools, hatchling,
// flit_core, pdm.backend, maturin и т.д.).
// ZERO shell-интерполяция: только yv::unix_util::run_subprocess и VirtualEnvironment!
// Пространство имён: yv::build_frontend

#include "yv/build_backend.hpp"
#include "yv/build_frontend/config.hpp"
#include "yv/virtualenv.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::build_frontend {

// ============================================================
// Хук установки зависимостей сборки (build-system.requires + dynamic requires)
// ============================================================

struct InstallBuildRequiresInput {
    /// Python интерпретатор (целевой или внутри временного build-venv).
    std::filesystem::path python_executable;
    /// Каталог виртуального окружения сборки (если создано изолированное).
    std::optional<std::filesystem::path> build_venv;
    /// Требования к установке (PEP 508).
    std::vector<yv::Requirement> requirements;
};

/// Возвращает пустую строку при успехе или текст ошибки установки.
using InstallBuildRequiresFn =
    std::function<std::string(const InstallBuildRequiresInput&)>;

// ============================================================
// SourceBuild — фронтенд сборки исходного дерева
// ============================================================

class SourceBuild {
public:
    SourceBuild() = default;
    ~SourceBuild();

    SourceBuild(const SourceBuild&) = delete;
    SourceBuild& operator=(const SourceBuild&) = delete;
    SourceBuild(SourceBuild&&) noexcept;
    SourceBuild& operator=(SourceBuild&&) noexcept;

    // --- Конфигурация ---

    /// Инициализировать сборку для каталога исходников.
    /// Автоматически читает `pyproject.toml`, создаёт временное изолированное окружение
    /// (если `!options.no_build_isolation` и бэкенд не нативный), вызывает `install_requires`
    /// для `build-system.requires`.
    std::variant<std::monostate, BuildFrontendError> setup(
        std::filesystem::path source_dir,
        BuildFrontendOptions options = {},
        InstallBuildRequiresFn install_requires = {},
        std::optional<BuildBackendConfig> config_override = std::nullopt);

    /// Инициализировать сборку с явно заданным BuildBackendConfig (без повторного чтения pyproject.toml).
    std::variant<std::monostate, BuildFrontendError> setup_with_config(
        std::filesystem::path source_dir,
        BuildBackendConfig config,
        BuildFrontendOptions options = {},
        InstallBuildRequiresFn install_requires = {});

    // --- Обычные хуки сборки (PEP 517 / PEP 660) ---

    /// `get_requires_for_build_wheel(config_settings)` — динамические build-зависимости.
    std::variant<std::vector<yv::Requirement>, BuildFrontendError>
    get_requires_for_build_wheel();

    /// `get_requires_for_build_sdist(config_settings)`.
    std::variant<std::vector<yv::Requirement>, BuildFrontendError>
    get_requires_for_build_sdist();

    /// `get_requires_for_build_editable(config_settings)` (PEP 660).
    std::variant<std::vector<yv::Requirement>, BuildFrontendError>
    get_requires_for_build_editable();

    /// `prepare_metadata_for_build_wheel(metadata_directory, config_settings)`.
    /// Возвращает каталог созданного `.dist-info` внутри `metadata_dir`.
    std::variant<BuildArtifact, BuildFrontendError>
    prepare_metadata_for_build_wheel(const std::filesystem::path& metadata_dir);

    /// `prepare_metadata_for_build_editable(metadata_directory, config_settings)`.
    std::variant<BuildArtifact, BuildFrontendError>
    prepare_metadata_for_build_editable(const std::filesystem::path& metadata_dir);

    /// `build_wheel(wheel_directory, config_settings, metadata_directory)`.
    std::variant<BuildArtifact, BuildFrontendError>
    build_wheel(const std::filesystem::path& wheel_dir);

    /// `build_sdist(sdist_directory, config_settings)`.
    std::variant<BuildArtifact, BuildFrontendError>
    build_sdist(const std::filesystem::path& sdist_dir);

    /// `build_editable(wheel_directory, config_settings, metadata_directory)` (PEP 660).
    std::variant<BuildArtifact, BuildFrontendError>
    build_editable(const std::filesystem::path& wheel_dir);

    // --- Интроспекция ---

    const std::filesystem::path& source_dir() const noexcept { return source_dir_; }
    const BuildBackendConfig& build_config() const noexcept { return config_; }
    const BuildFrontendOptions& options() const noexcept { return options_; }
    bool is_setup() const noexcept { return is_setup_; }
    bool is_native_backend() const noexcept { return config_.is_native_backend(); }
    const std::filesystem::path& python_executable() const noexcept { return python_executable_; }
    const std::optional<std::filesystem::path>& build_venv_path() const noexcept {
        return build_venv_root_;
    }

    /// Установить путь metadata_directory для последующего build_wheel (оптимизация PEP 517).
    void set_metadata_directory(std::filesystem::path dir) {
        metadata_directory_ = std::move(dir);
    }

    // --- Вспомогательные статические функции (экспонированы для тестирования) ---

    /// Сгенерировать Python-скрипт PEP 517 запускателя для указанного хука.
    static std::string build_pep517_runner_script();
    static std::string build_pep517_runner_script(std::string_view backend_spec,
                                                  std::optional<std::string> backend_path);

    /// Проверить, является ли имя бэкенда нативным (`uv_build` / `yv_build`).
    static bool is_native_backend_name(std::string_view backend);

private:
    /// Запустить нативный C++ бэкенд (`yv::build_backend`) через временный адаптер.
    std::variant<std::monostate, BuildFrontendError> prepare_native();

    /// Выполнить хук PEP 517 в изолированном Python-процессе без вызова shell.
    /// Возвращает stdout (JSON-ответ бэкенда) или ошибку.
    std::variant<std::string, BuildFrontendError> run_pep517_hook(
        std::string_view hook_name,
        const std::vector<std::string>& extra_args,
        const std::filesystem::path& work_dir);

    /// Загрузка и кэширование настроек `[tool.uv.build-backend]` / `[tool.yv.build-backend]`.
    yv::build_backend::BuildBackendSettings native_settings() const;

    /// Сериализовать options_.config_settings в JSON для передачи в PEP 517 раннер.
    std::string hooks_config_json() const;

    /// Применить динамические build requires через колбэк `install_requires_`.
    std::optional<BuildFrontendError> install_dynamic_requires(
        const std::vector<yv::Requirement>& reqs);

    std::filesystem::path source_dir_;
    BuildBackendConfig config_;
    BuildFrontendOptions options_;
    InstallBuildRequiresFn install_requires_;
    std::filesystem::path python_executable_;
    std::optional<std::filesystem::path> build_venv_root_;
    std::optional<yv::virtualenv::VirtualEnvironment> build_venv_;
    std::optional<std::filesystem::path> metadata_directory_;
    bool is_setup_{false};
};

} // namespace yv::build_frontend
