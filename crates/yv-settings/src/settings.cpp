// yv-settings/src/settings.cpp: совместимый адаптер ConfigSettings поверх ResolvedSettings.
#include "yv/settings.hpp"

namespace yv::settings {

ConfigSettings ConfigSettings::defaults() {
    ConfigSettings s;
    s.index_url.push_back("https://pypi.org/simple/");
    s.concurrency = Concurrency{50, 4, 8};
    s.link_mode = LinkMode::Symlink;
    s.preview = PreviewMode::Disabled;
    return s;
}

ConfigSettings ConfigSettings::from_resolved(const ResolvedSettings& resolved) {
    ConfigSettings s;
    s.index_url = resolved.index_url;
    if (s.index_url.empty()) {
        s.index_url.push_back("https://pypi.org/simple/");
    }
    s.extra_index_url = resolved.extra_index_url;
    s.find_links = resolved.find_links;
    s.no_build = resolved.no_build;
    for (const auto& pkg : resolved.no_build_isolation_package) {
        s.no_build_package.push_back(pkg.raw());
    }
    switch (resolved.keyring_provider) {
        case yv::configuration::KeyringProviderType::Disabled:
            s.keyring_provider = "disabled";
            break;
        case yv::configuration::KeyringProviderType::Subprocess:
            s.keyring_provider = "subprocess";
            break;
        case yv::configuration::KeyringProviderType::Auto:
            s.keyring_provider = "auto";
            break;
    }
    s.concurrency.downloads = resolved.concurrent_downloads;
    s.concurrency.builds = resolved.concurrent_builds;
    s.concurrency.installs = resolved.concurrent_installs;
    switch (resolved.link_mode) {
        case yv::configuration::LinkMode::Clone:
            s.link_mode = LinkMode::Clone;
            break;
        case yv::configuration::LinkMode::Copy:
            s.link_mode = LinkMode::Copy;
            break;
        case yv::configuration::LinkMode::Hardlink:
            s.link_mode = LinkMode::Hardlink;
            break;
        case yv::configuration::LinkMode::Symlink:
            s.link_mode = LinkMode::Symlink;
            break;
    }
    s.preview = resolved.preview == yv::configuration::PreviewMode::Enabled
                    ? PreviewMode::Enabled
                    : PreviewMode::Disabled;
    s.no_build_isolation = resolved.no_build_isolation;
    s.reinstall = resolved.reinstall;
    s.no_cache = resolved.no_cache;
    s.offline = resolved.offline;
    if (resolved.cache_dir.has_value()) {
        s.cache_dir = *resolved.cache_dir;
    }
    if (resolved.python_install_mirror.has_value()) {
        s.install_mirrors.python_install_mirror = *resolved.python_install_mirror;
    }
    if (resolved.pypy_install_mirror.has_value()) {
        s.install_mirrors.pypy_install_mirror = *resolved.pypy_install_mirror;
    }
    switch (resolved.index_strategy) {
        case yv::configuration::IndexStrategy::FirstIndex:
            s.index_strategy.kind = IndexStrategy::FirstIndex;
            break;
        case yv::configuration::IndexStrategy::UnsafeBestMatch:
            s.index_strategy.kind = IndexStrategy::UnsafeBestMatch;
            break;
        case yv::configuration::IndexStrategy::UnsafeFirstMatch:
            s.index_strategy.kind = IndexStrategy::UnsafeAnyMatch;
            break;
    }
    s.source_strategy.kind = resolved.no_sources ? SourceStrategy::Disabled : SourceStrategy::Enabled;
    return s;
}

} // namespace yv::settings
