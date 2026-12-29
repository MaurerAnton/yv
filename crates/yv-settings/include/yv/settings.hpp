#pragma once

// yv-settings.hpp: зонтичный заголовок крейта yv-settings.
// Объединяет новые модульные заголовки (combine.hpp, options.hpp, parse.hpp)
// и сохраняет обратную совместимость со структурой ConfigSettings.

#include "yv/settings/combine.hpp"
#include "yv/settings/options.hpp"
#include "yv/settings/parse.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::settings {

// ============================================================================
// Обратная совместимость с существующим API ConfigSettings
// ============================================================================

struct Concurrency {
    std::uint32_t downloads{50};
    std::uint32_t builds{4};
    std::uint32_t installs{8};
};

enum class LinkMode { Clone, Copy, Hardlink, Symlink };

enum class PreviewMode { Disabled, Enabled };

struct InstallMirrors {
    std::string python_install_mirror;
    std::string pypy_install_mirror;
};

struct IndexStrategy {
    enum Kind { FirstIndex, UnsafeBestMatch, UnsafeAnyMatch };
    Kind kind{FirstIndex};
};

struct SourceStrategy {
    enum Kind { Enabled, Disabled, UnsafeBestMatch };
    Kind kind{Enabled};
};

struct ConfigSettings {
    std::vector<std::string> index_url;
    std::vector<std::string> extra_index_url;
    std::vector<std::string> find_links;
    std::vector<std::string> no_build;
    std::vector<std::string> no_build_package;
    std::vector<std::string> only_build;
    std::vector<std::string> only_build_package;
    std::string keyring_provider;
    Concurrency concurrency;
    LinkMode link_mode{LinkMode::Symlink};
    PreviewMode preview{PreviewMode::Disabled};
    bool no_build_isolation{false};
    bool reinstall{false};
    bool no_cache{false};
    bool offline{false};
    bool no_progress{false};
    bool emit_index_url{false};
    bool emit_find_links{false};
    bool emit_build_options{false};
    std::string cache_dir;
    std::string python_preference;
    InstallMirrors install_mirrors;
    IndexStrategy index_strategy;
    SourceStrategy source_strategy;

    /// Построить конфигурацию по умолчанию (совместимость с legacy-вызовами).
    static ConfigSettings defaults();

    /// Преобразовать итоговую структуру ResolvedSettings в ConfigSettings.
    static ConfigSettings from_resolved(const ResolvedSettings& resolved);
};

} // namespace yv::settings
