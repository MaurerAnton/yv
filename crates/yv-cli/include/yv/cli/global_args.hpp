#pragma once

#include "yv/cli/types.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace yv::cli {

// Опции выбора индексов пакетов (PyPI, зеркала, find-links).
struct IndexArgs {
    std::optional<std::string> index;
    std::optional<std::string> default_index;
    std::optional<std::string> index_url;
    std::vector<std::string> extra_index_url;
    std::vector<std::string> find_links;
    bool no_index = false;
    IndexStrategy index_strategy = IndexStrategy::FirstIndex;
    KeyringProviderType keyring_provider = KeyringProviderType::Disabled;
};

// Опции разрешения зависимостей и сборки.
struct ResolverArgs {
    bool upgrade = false;
    std::vector<std::string> upgrade_package;
    ResolutionMode resolution = ResolutionMode::Highest;
    PrereleaseMode prerelease = PrereleaseMode::IfNecessary;
    ForkStrategy fork_strategy = ForkStrategy::Fewest;
    std::optional<std::string> exclude_newer;
    bool no_sources = false;
    std::vector<std::filesystem::path> constraints;
    std::vector<std::filesystem::path> overrides;
    std::vector<std::string> excludes;
    std::vector<std::filesystem::path> build_constraints;
    std::vector<std::string> no_binary;
    std::vector<std::string> no_build;
    bool no_build_isolation = false;
    std::optional<TorchMode> torch_backend;
    std::vector<std::string> config_settings;
};

// Опции установки пакетов в окружение.
struct InstallerArgs {
    bool reinstall = false;
    std::vector<std::string> reinstall_package;
    LinkMode link_mode = LinkMode::Clone;
    bool compile_bytecode = false;
    bool no_deps = false;
    bool strict = false;

    // Дополнительные флаги установки.
    bool no_editable = false;
    bool no_install_project = false;
    bool no_install_workspace = false;
    bool inexact = false;
    bool exact = false;
};

// Глобальные опции, действующие для всех подкоманд yv/uv.
struct GlobalArgs {
    int quiet = 0;
    int verbose = 0;
    ColorChoice color = ColorChoice::Auto;
    bool no_color = false;

    bool no_config = false;
    std::optional<std::filesystem::path> config_file;

    std::optional<std::filesystem::path> cache_dir;
    bool no_cache = false;
    bool offline = false;

    bool managed_python = false;
    bool no_managed_python = false;
    std::optional<PythonPreference> python_preference;
    PythonDownloads python_downloads = PythonDownloads::Automatic;

    std::optional<std::filesystem::path> directory;
    std::optional<std::filesystem::path> project;

    bool preview = false;
    std::vector<std::string> preview_features;
    bool all_preview_features = false;

    bool native_tls = false;
    std::vector<std::string> allow_insecure_host;
    bool no_progress = false;
    bool show_settings = false;

    // Дополнительные глобальные флаги из uv 0.14.0.
    std::vector<std::string> allow_insecure_host_noncompliant = {};
    bool refresh = false;

    // Проброшенные профильные опции (индексы, резолвер, установщик) для текущей команды.
    IndexArgs index;
    ResolverArgs resolver;
    InstallerArgs installer;
};

}  // namespace yv::cli
