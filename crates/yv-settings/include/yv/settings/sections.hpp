#pragma once

// yv-settings/sections.hpp: секционированные структуры опций uv
// (TlsOptions, CacheOptions, NetworkOptions, PythonOptions, ResolverOptions,
// InstallOptions, PublishOptions, PipOptions).
// Порт uv-settings 0.14.0.

#include "yv/normalize.hpp"
#include "yv/pep508.hpp"
#include "yv/settings/combine.hpp"
#include "yv/workspace/sources.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace yv::settings {

struct TlsOptions {
    std::optional<std::vector<std::string>> tls_ca_store;
    std::optional<bool> system_certs;

    /// Слить TLS-опции: старший уровень, задавший любой ключ, перекрывает остальные.
    [[nodiscard]] TlsOptions combine(const TlsOptions& other) const;
    bool operator==(const TlsOptions&) const = default;
};

struct CacheOptions {
    std::optional<bool> no_cache;
    std::optional<std::string> cache_dir;

    /// Слить опции кэша с приоритетом текущего объекта.
    [[nodiscard]] CacheOptions combine(const CacheOptions& other) const;
    bool operator==(const CacheOptions&) const = default;
};

struct NetworkOptions {
    std::optional<bool> native_tls;
    std::optional<std::vector<std::string>> allow_insecure_host;
    std::optional<std::uint32_t> concurrent_downloads;
    std::optional<std::uint32_t> concurrent_builds;
    std::optional<std::uint32_t> concurrent_installs;
    std::optional<std::uint32_t> concurrent_cache_reads;
    TlsOptions tls;

    /// Слить сетевые опции с приоритетом текущего объекта.
    [[nodiscard]] NetworkOptions combine(const NetworkOptions& other) const;
    bool operator==(const NetworkOptions&) const = default;
};

struct PythonOptions {
    std::optional<bool> managed_python;
    std::optional<bool> no_managed_python;
    std::optional<std::string> python_preference;
    std::optional<std::string> python_downloads;
    std::optional<std::string> python_install_mirror;
    std::optional<std::string> pypy_install_mirror;
    std::optional<std::string> python_version;
    std::optional<std::string> python_bin_dir;
    std::optional<std::string> python_install_dir;
    std::optional<std::string> python_arch;
    std::optional<std::string> python_implementation;

    /// Слить опции Python с приоритетом текущего объекта.
    [[nodiscard]] PythonOptions combine(const PythonOptions& other) const;
    bool operator==(const PythonOptions&) const = default;
};

struct ResolverOptions {
    std::optional<std::string> resolution;
    std::optional<std::string> prerelease;
    std::optional<std::vector<std::string>> prerelease_package;
    std::optional<std::string> fork_strategy;
    std::optional<std::string> index_strategy;
    std::optional<std::string> keyring_provider;
    std::optional<std::string> exclude_newer;
    std::optional<std::vector<yv::Requirement>> override_dependencies;
    std::optional<std::vector<yv::Requirement>> constraint_dependencies;
    std::optional<std::vector<yv::Requirement>> build_constraint_dependencies;
    std::optional<std::vector<yv::PackageName>> exclude_dependencies;
    std::optional<std::vector<std::string>> environments;
    std::optional<std::vector<std::string>> required_environments;
    std::optional<bool> no_sources;
    std::optional<std::vector<yv::PackageName>> no_sources_package;
    std::optional<std::string> torch_backend;
    std::optional<std::string> required_version;
    std::optional<std::string> python;
    std::optional<bool> system_python;
    std::optional<bool> break_system_packages;
    std::optional<std::vector<yv::PackageName>> no_binary;
    std::optional<std::vector<yv::PackageName>> no_build;
    std::optional<std::vector<yv::PackageName>> no_build_package;
    std::optional<std::vector<yv::PackageName>> only_binary;
    std::optional<std::vector<yv::PackageName>> only_build;

    /// Слить опции резолвера с приоритетом текущего объекта.
    [[nodiscard]] ResolverOptions combine(const ResolverOptions& other) const;
    bool operator==(const ResolverOptions&) const = default;
};

struct InstallOptions {
    std::optional<bool> compile_bytecode;
    std::optional<std::string> link_mode;
    std::optional<bool> no_build_isolation;
    std::optional<std::vector<yv::PackageName>> no_build_isolation_package;
    std::optional<bool> reinstall;
    std::optional<bool> upgrade;
    std::optional<std::map<std::string, std::vector<std::string>>> config_settings;
    std::optional<bool> no_editable;

    /// Слить опции установки с приоритетом текущего объекта.
    [[nodiscard]] InstallOptions combine(const InstallOptions& other) const;
    bool operator==(const InstallOptions&) const = default;
};

struct PublishOptions {
    std::optional<std::string> publish_url;
    std::optional<std::string> check_url;
    std::optional<bool> trusted_publishing;
    std::optional<std::vector<std::string>> trusted_host;

    /// Слить опции публикации с приоритетом текущего объекта.
    [[nodiscard]] PublishOptions combine(const PublishOptions& other) const;
    bool operator==(const PublishOptions&) const = default;
};

struct PipOptions {
    std::optional<std::string> index_url;
    std::optional<std::vector<std::string>> extra_index_url;
    std::optional<std::vector<yv::workspace::Index>> index;
    std::optional<yv::workspace::Index> default_index;
    std::optional<std::vector<std::string>> find_links;
    std::optional<bool> no_index;
    std::optional<std::string> index_strategy;
    std::optional<std::string> keyring_provider;
    std::optional<std::vector<std::string>> allow_insecure_host;
    std::optional<bool> native_tls;
    std::optional<bool> offline;
    std::optional<bool> no_cache;
    std::optional<std::string> cache_dir;
    std::optional<bool> preview;
    std::optional<std::string> python_preference;
    std::optional<std::string> python_downloads;
    std::optional<bool> managed_python;
    std::optional<bool> no_managed_python;
    std::optional<bool> system;
    std::optional<bool> break_system_packages;
    std::optional<std::string> resolution;
    std::optional<std::string> prerelease;
    std::optional<std::string> fork_strategy;
    std::optional<std::string> exclude_newer;
    std::optional<std::string> link_mode;
    std::optional<bool> compile_bytecode;
    std::optional<std::vector<yv::PackageName>> no_binary;
    std::optional<std::vector<yv::PackageName>> no_build;
    std::optional<bool> no_build_isolation;
    std::optional<std::vector<yv::PackageName>> no_build_isolation_package;
    std::optional<bool> reinstall;
    std::optional<bool> upgrade;
    std::optional<std::map<std::string, std::vector<std::string>>> config_settings;
    std::optional<std::uint32_t> concurrent_downloads;
    std::optional<std::uint32_t> concurrent_builds;
    std::optional<std::uint32_t> concurrent_installs;
    std::optional<std::string> publish_url;
    std::optional<std::string> check_url;
    std::optional<std::string> torch_backend;
    std::optional<std::string> required_version;
    std::optional<std::vector<yv::PackageName>> exclude_dependencies;
    std::optional<std::vector<yv::Requirement>> override_dependencies;
    std::optional<std::vector<yv::Requirement>> constraint_dependencies;
    std::optional<std::vector<std::string>> environments;
    std::optional<std::vector<std::string>> required_environments;

    /// Слить опции pip с приоритетом текущего объекта.
    [[nodiscard]] PipOptions combine(const PipOptions& other) const;
    bool operator==(const PipOptions&) const = default;
};

} // namespace yv::settings
