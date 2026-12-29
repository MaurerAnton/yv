#pragma once

// yv-dispatch: BuildDispatch — разрывает циклические зависимости между резолвером,
// установщиком и фронтендом сборки (PEP 517 / PEP 518 / PEP 660).
// Порт upstream crates/uv-dispatch/src/lib.rs (0.14.0) на C++20.
// Пространство имён: yv::dispatch

#include "yv/build_frontend.hpp"
#include "yv/cache.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/configuration.hpp"
#include "yv/distribution/database.hpp"
#include "yv/distribution_types.hpp"
#include "yv/install_wheel.hpp"
#include "yv/installer.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/resolver.hpp"
#include "yv/resolver_types.hpp"
#include "yv/types.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace yv::dispatch {

/// Ошибка диспетчера сборки (паритет с `BuildDispatchError`).
class BuildDispatchError : public std::runtime_error {
public:
    enum class Kind : std::uint8_t {
        BuildFrontend,
        BuildBackend,
        Resolve,
        Prepare,
        Install,
        CyclicBuildDependency,
        InvalidSource,
        Io,
    };

    Kind kind{Kind::BuildFrontend};
    std::string detail;

    BuildDispatchError(Kind k, std::string msg, std::string det = {})
        : std::runtime_error(std::move(msg)), kind(k), detail(std::move(det)) {}
};

/// Конфигурация контекста сборки для `BuildDispatch`.
struct BuildDispatchConfig {
    yv::client::RegistryClient* client{nullptr};
    yv::cache::Cache* cache{nullptr};
    std::optional<yv::python::Interpreter> interpreter;
    std::filesystem::path python_executable{"python3"};
    yv::dist::IndexLocations index_locations;
    yv::configuration::BuildOptions build_options;
    yv::dist::ConfigSettings config_settings;
    yv::types::BuildIsolation build_isolation{yv::types::BuildIsolation::isolated()};
    yv::install::LinkMode link_mode{yv::install::LinkMode::Clone};
    yv::types::HashStrategy hash_strategy{yv::types::HashStrategy::None};
    std::optional<yv::dist::ExcludeNewer> exclude_newer;
    std::map<std::string, std::string> extra_env_vars;
    std::size_t concurrency{0};
    bool offline{false};
};

/// Координатор изолированной и нативной сборки дистрибутивов из исходников.
/// Реализует разрешение и установку `build-system.requires` + динамических зависимостей
/// сборки через `Resolver` -> `DistributionDatabase` -> `Installer` с защитой от циклов.
class BuildDispatch {
public:
    BuildDispatch() = default;
    explicit BuildDispatch(BuildDispatchConfig config);

    /// Доступ к конфигурации.
    const BuildDispatchConfig& config() const noexcept { return config_; }
    BuildDispatchConfig& config() noexcept { return config_; }

    /// Эффективный путь к исполняемому файлу Python.
    std::filesystem::path effective_python() const;

    /// Построить `yv::dist::BuildHooks`, делегирующий сборку и извлечение метаданных
    /// данному `BuildDispatch` (для подключения к `DistributionDatabase`).
    yv::dist::BuildHooks make_build_hooks();

    /// Создать готовый `DistributionDatabase` с подключёнными хуками сборки.
    std::unique_ptr<yv::dist::DistributionDatabase> make_distribution_database();

    /// Разрешить требования сборки (`build-system.requires` / `get_requires_for_build_*`)
    /// с проверкой циклов через `build_stack`.
    yv::resolver::ResolutionGraph resolve_build_requirements(
        const std::vector<yv::Requirement>& requirements,
        yv::types::BuildStack& build_stack);

    /// Установить разрешённые зависимости сборки в изолированное виртуальное окружение.
    yv::installer::InstallReport install_build_requirements(
        const yv::resolver::ResolutionGraph& graph,
        const std::filesystem::path& build_venv,
        const std::filesystem::path& build_python,
        yv::types::BuildStack& build_stack);

    /// Сформировать коллбэк `InstallBuildRequiresFn` для `yv::build_frontend::SourceBuild`.
    yv::build_frontend::InstallBuildRequiresFn make_install_requires_hook(
        std::shared_ptr<yv::types::BuildStack> build_stack);

    /// Настроить и инициализировать `SourceBuild` для каталога исходников.
    std::variant<std::unique_ptr<yv::build_frontend::SourceBuild>, BuildDispatchError>
    setup_build(
        const std::filesystem::path& source_dir,
        bool editable = false,
        std::optional<yv::build_frontend::BuildBackendConfig> config_override = std::nullopt,
        std::shared_ptr<yv::types::BuildStack> build_stack = nullptr);

    /// Собрать wheel (или editable wheel по PEP 660) из каталога исходников.
    std::variant<yv::build_frontend::BuildArtifact, BuildDispatchError>
    build_wheel_artifact(
        const std::filesystem::path& source_dir,
        const std::filesystem::path& output_dir,
        bool editable = false,
        std::optional<yv::build_frontend::BuildBackendConfig> config_override = std::nullopt,
        std::shared_ptr<yv::types::BuildStack> build_stack = nullptr);

    /// Собрать sdist (`.tar.gz`) из каталога исходников.
    std::variant<yv::build_frontend::BuildArtifact, BuildDispatchError>
    build_sdist_artifact(
        const std::filesystem::path& source_dir,
        const std::filesystem::path& output_dir,
        std::optional<yv::build_frontend::BuildBackendConfig> config_override = std::nullopt,
        std::shared_ptr<yv::types::BuildStack> build_stack = nullptr);

    /// Подготовить метаданные `.dist-info` без полной сборки wheel (PEP 517).
    std::variant<yv::build_frontend::BuildArtifact, BuildDispatchError>
    prepare_metadata_artifact(
        const std::filesystem::path& source_dir,
        const std::filesystem::path& metadata_dir,
        bool editable = false,
        std::optional<yv::build_frontend::BuildBackendConfig> config_override = std::nullopt,
        std::shared_ptr<yv::types::BuildStack> build_stack = nullptr);

    // --- Обратная совместимость с ранним API BuildDispatch ---

    bool setup(const std::string& source_dir, const std::string& wheel_dir);
    bool build_wheel(const std::string& source_dir,
                     const std::string& output_dir,
                     const std::string& backend = "");
    bool build_sdist(const std::string& source_dir, const std::string& output_dir);
    std::string build_env_path() const;

private:
    yv::build_frontend::BuildFrontendOptions make_frontend_options(
        const yv::dist::ConfigSettings* override_settings = nullptr) const;

    BuildDispatchConfig config_;
    std::string temp_dir_;
    std::string source_dir_;
    std::string wheel_dir_;
};

} // namespace yv::dispatch
