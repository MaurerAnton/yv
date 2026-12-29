#pragma once

// yv-settings/options.hpp: корневая структура Options, FilesystemOptions (загрузка и
// иерархический поиск uv.toml/yv.toml/pyproject.toml) и итоговая структура ResolvedSettings.
// Порт апстрим-крейта uv-settings 0.14.0.

#include "yv/configuration.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/pypi_types.hpp"
#include "yv/python_types.hpp"
#include "yv/settings/combine.hpp"
#include "yv/settings/sections.hpp"
#include "yv/static.hpp"
#include "yv/torch.hpp"
#include "yv/workspace/sources.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::settings {

// ============================================================================
// Корневая структура Options (uv.toml / [tool.uv] / переменные окружения / CLI)
// ============================================================================

struct Options {
    // Источники пакетов
    std::optional<std::string> index_url;
    std::optional<std::vector<std::string>> extra_index_url;
    std::optional<std::vector<yv::workspace::Index>> index;
    std::optional<yv::workspace::Index> default_index;
    std::optional<std::vector<std::string>> find_links;
    std::optional<bool> no_index;

    // Индексы, аутентификация, сеть и кэш
    std::optional<std::string> index_strategy;
    std::optional<std::string> keyring_provider;
    std::optional<std::vector<std::string>> allow_insecure_host;
    std::optional<bool> native_tls;
    std::optional<bool> offline;
    std::optional<bool> no_cache;
    std::optional<std::string> cache_dir;

    // Preview и Python
    std::optional<bool> preview;
    std::optional<std::string> python_preference;
    std::optional<std::string> python_downloads;
    std::optional<bool> managed_python;
    std::optional<bool> no_managed_python;
    std::optional<std::string> python_install_mirror;
    std::optional<std::string> pypy_install_mirror;

    // Резолвинг и зависимости
    std::optional<std::string> resolution;
    std::optional<std::string> prerelease;
    std::optional<std::string> fork_strategy;
    std::optional<std::string> exclude_newer;
    std::optional<std::vector<yv::Requirement>> override_dependencies;
    std::optional<std::vector<yv::Requirement>> constraint_dependencies;
    std::optional<std::vector<yv::PackageName>> exclude_dependencies;
    std::optional<std::vector<std::string>> environments;
    std::optional<std::vector<std::string>> required_environments;
    std::optional<std::vector<std::string>> default_groups;
    std::optional<bool> no_sources;

    // Сборка и установка
    std::optional<std::string> link_mode;
    std::optional<bool> compile_bytecode;
    std::optional<std::vector<yv::PackageName>> no_binary;
    std::optional<std::vector<yv::PackageName>> no_build;
    std::optional<bool> no_build_isolation;
    std::optional<std::vector<yv::PackageName>> no_build_isolation_package;
    std::optional<bool> reinstall;
    std::optional<bool> upgrade;
    std::optional<std::map<std::string, std::vector<std::string>>> config_settings;

    // Параллелизм
    std::optional<std::uint32_t> concurrent_downloads;
    std::optional<std::uint32_t> concurrent_builds;
    std::optional<std::uint32_t> concurrent_installs;

    // Публикация и прочее
    std::optional<std::string> publish_url;
    std::optional<std::string> check_url;
    std::optional<std::string> torch_backend;
    std::optional<std::string> required_version;
    std::optional<bool> no_config;
    std::optional<bool> no_system_config;

    // Вложенные группы опций
    std::optional<PipOptions> pip;
    std::optional<ResolverOptions> resolver;
    std::optional<InstallOptions> install;
    std::optional<PublishOptions> publish;
    std::optional<PythonOptions> python;
    std::optional<CacheOptions> cache;
    std::optional<NetworkOptions> network;
    TlsOptions tls;

    // Происхождение и предупреждения
    std::filesystem::path origin_path;
    std::string origin;
    std::vector<std::string> unknown_keys;

    /// Прочитать все переменные окружения UV_* / YV_*.
    static Options from_env();

    /// Прочитать переменные окружения, относящиеся к секции pip (UV_PIP_* / YV_PIP_*).
    static Options from_env_pip();

    /// Слить две структуры Options с приоритетом текущего объекта.
    [[nodiscard]] Options combine(const Options& other) const;

    /// Преобразовать относительные пути и file-URL относительно root_dir.
    [[nodiscard]] Options relative_to(const std::filesystem::path& root_dir) const;
};

// ============================================================================
// FilesystemOptions: загрузка и иерархический поиск конфигурационных файлов
// ============================================================================

class FilesystemOptions {
public:
    Options options;
    std::filesystem::path root_dir;

    FilesystemOptions() = default;
    explicit FilesystemOptions(Options opts, std::filesystem::path root = {});

    /// Вернуть внутренний Options.
    [[nodiscard]] const Options& into_options() const { return options; }

    /// Разобрать корневой файл `uv.toml` / `yv.toml`.
    static FilesystemOptions from_toml_file(const std::filesystem::path& path);

    /// Разобрать `pyproject.toml` (секции `[tool.uv]` / `[tool.yv]`).
    static FilesystemOptions from_pyproject_toml(const std::filesystem::path& path);

    /// Разобрать строку TOML как `uv.toml`.
    static Options parse_toml_string(std::string_view content,
                                     std::string_view origin_name = "uv.toml");

    /// Разобрать строку `pyproject.toml`, прочитав `[tool.uv]` / `[tool.yv]`.
    static std::optional<Options> parse_pyproject_string(std::string_view content);

    /// Пользовательский конфиг (`~/.config/uv/uv.toml` и `yv.toml`).
    static std::optional<FilesystemOptions> user();

    /// Системный конфиг (`/etc/uv/uv.toml`), если не отключён `no_system_config`.
    static std::optional<FilesystemOptions> system(bool no_system_config = false);

    /// Иерархический поиск конфигурации от start_dir вверх по дереву каталогов.
    static std::optional<FilesystemOptions> find(const std::filesystem::path& start_dir);

    /// Загрузить конфигурацию из одного каталога (сначала uv.toml/yv.toml, затем pyproject.toml).
    static std::optional<FilesystemOptions> from_directory(const std::filesystem::path& dir);

    /// Полная иерархическая загрузка и слияние (explicit/UV_CONFIG_FILE > project > user > system).
    static std::optional<FilesystemOptions> discover(
        const std::filesystem::path& project_dir,
        std::optional<std::filesystem::path> explicit_config_file = std::nullopt,
        bool no_config = false,
        bool no_system_config = false);
};

// ============================================================================
// ResolvedSettings: итоговая объединённая конфигурация (CLI > env > fs)
// ============================================================================

struct ResolvedSettings {
    std::vector<std::string> index_url;
    std::vector<std::string> extra_index_url;
    std::vector<yv::workspace::Index> index;
    std::optional<yv::workspace::Index> default_index;
    std::vector<std::string> find_links;
    bool no_index{false};
    yv::configuration::IndexStrategy index_strategy{yv::configuration::IndexStrategy::FirstIndex};
    yv::configuration::KeyringProviderType keyring_provider{yv::configuration::KeyringProviderType::Auto};
    std::vector<std::string> allow_insecure_host;
    bool native_tls{false};
    bool offline{false};
    bool no_cache{false};
    std::optional<std::string> cache_dir;
    yv::configuration::PreviewMode preview{yv::configuration::PreviewMode::Disabled};
    yv::configuration::PythonPreference python_preference{yv::configuration::PythonPreference::Managed};
    std::optional<std::string> python_downloads;
    bool managed_python{false};
    bool no_managed_python{false};
    yv::configuration::ResolutionMode resolution{yv::configuration::ResolutionMode::Highest};
    yv::configuration::PrereleaseMode prerelease{yv::configuration::PrereleaseMode::IfNecessary};
    yv::configuration::ForkStrategy fork_strategy{yv::configuration::ForkStrategy::Fewest};
    std::optional<std::string> exclude_newer;
    yv::configuration::LinkMode link_mode{yv::configuration::LinkMode::Clone};
    bool compile_bytecode{false};
    std::vector<std::string> no_binary;
    std::vector<std::string> no_build;
    bool no_build_isolation{false};
    std::vector<yv::PackageName> no_build_isolation_package;
    bool reinstall{false};
    bool upgrade{false};
    std::map<std::string, std::vector<std::string>> config_settings;
    std::uint32_t concurrent_downloads{50};
    std::uint32_t concurrent_builds{4};
    std::uint32_t concurrent_installs{8};
    std::optional<std::string> publish_url;
    std::optional<std::string> check_url;
    std::optional<std::string> torch_backend;
    std::optional<std::string> required_version;
    std::vector<yv::PackageName> exclude_dependencies;
    std::vector<yv::Requirement> override_dependencies;
    std::vector<yv::Requirement> constraint_dependencies;
    std::vector<std::string> environments;
    std::vector<std::string> required_environments;
    std::vector<std::string> default_groups;
    bool no_sources{false};
    std::optional<std::string> python_install_mirror;
    std::optional<std::string> pypy_install_mirror;
    std::vector<std::string> warnings;

    /// Объединить CLI, env и filesystem-опции (приоритет: cli > env > fs).
    static ResolvedSettings combine(const Options& cli_opts,
                                    const Options& env_opts,
                                    const Options& fs_opts);

    /// Удобный вызов поверх combine() с учётом переменных окружения.
    static ResolvedSettings resolve(const Options& cli_opts,
                                    const std::optional<FilesystemOptions>& fs_opts = std::nullopt);
};

/// Вспомогательные парсеры строковых значений в перечисления конфигурации.
std::optional<yv::configuration::IndexStrategy> parse_index_strategy(std::string_view value);
std::optional<yv::configuration::KeyringProviderType> parse_keyring_provider(std::string_view value);
std::optional<yv::configuration::PythonPreference> parse_python_preference(std::string_view value);
std::optional<yv::configuration::ResolutionMode> parse_resolution_mode(std::string_view value);
std::optional<yv::configuration::PrereleaseMode> parse_prerelease_mode(std::string_view value);
std::optional<yv::configuration::ForkStrategy> parse_fork_strategy(std::string_view value);
std::optional<yv::configuration::LinkMode> parse_link_mode(std::string_view value);

} // namespace yv::settings
