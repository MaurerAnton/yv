// yv-settings/src/options_merge.cpp: парсеры строковых перечислений, нормализация путей
// relative_to и точка входа ResolvedSettings::resolve.

#include "yv/settings/options.hpp"

#include <algorithm>
#include <cctype>

namespace yv::settings {

namespace {

std::string to_lower_copy(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool starts_with_file_scheme(std::string_view s) {
    return s.size() >= 7 && to_lower_copy(s.substr(0, 7)) == "file://";
}

std::string resolve_path_or_file_url(std::string_view raw,
                                     const std::filesystem::path& root_dir) {
    if (raw.empty() || root_dir.empty()) {
        return std::string(raw);
    }
    const auto prefix_len = starts_with_file_scheme(raw) ? std::size_t{7} : std::size_t{0};
    std::string_view rest = raw.substr(prefix_len);
    if (rest.empty()) return std::string(raw);
    if (rest.front() == '/' || (rest.size() >= 2 && rest[1] == ':')) {
        return std::string(raw);
    }
    std::filesystem::path rel(rest);
    if (!rel.is_relative()) return std::string(raw);
    return (root_dir / rel).lexically_normal().string();
}

std::optional<std::vector<std::string>> resolve_vec_paths(
    const std::optional<std::vector<std::string>>& values,
    const std::filesystem::path& root_dir) {
    if (!values.has_value() || root_dir.empty()) return values;
    std::vector<std::string> out;
    out.reserve(values->size());
    for (const auto& v : *values) {
        out.push_back(resolve_path_or_file_url(v, root_dir));
    }
    return out;
}

} // namespace

std::optional<yv::configuration::IndexStrategy> parse_index_strategy(std::string_view value) {
    const auto lower = to_lower_copy(value);
    if (lower == "first-index") return yv::configuration::IndexStrategy::FirstIndex;
    if (lower == "unsafe-best-match") return yv::configuration::IndexStrategy::UnsafeBestMatch;
    if (lower == "unsafe-first-match" || lower == "unsafe-any-match") {
        return yv::configuration::IndexStrategy::UnsafeFirstMatch;
    }
    return std::nullopt;
}

std::optional<yv::configuration::KeyringProviderType> parse_keyring_provider(std::string_view value) {
    const auto lower = to_lower_copy(value);
    if (lower == "disabled") return yv::configuration::KeyringProviderType::Disabled;
    if (lower == "subprocess") return yv::configuration::KeyringProviderType::Subprocess;
    if (lower == "auto") return yv::configuration::KeyringProviderType::Auto;
    return std::nullopt;
}

std::optional<yv::configuration::PythonPreference> parse_python_preference(std::string_view value) {
    const auto lower = to_lower_copy(value);
    if (lower == "only-managed") return yv::configuration::PythonPreference::OnlyManaged;
    if (lower == "managed") return yv::configuration::PythonPreference::Managed;
    if (lower == "system") return yv::configuration::PythonPreference::System;
    if (lower == "only-system") return yv::configuration::PythonPreference::OnlySystem;
    return std::nullopt;
}

std::optional<yv::configuration::ResolutionMode> parse_resolution_mode(std::string_view value) {
    const auto lower = to_lower_copy(value);
    if (lower == "highest") return yv::configuration::ResolutionMode::Highest;
    if (lower == "lowest") return yv::configuration::ResolutionMode::Lowest;
    if (lower == "lowest-direct") return yv::configuration::ResolutionMode::LowestDirect;
    return std::nullopt;
}

std::optional<yv::configuration::PrereleaseMode> parse_prerelease_mode(std::string_view value) {
    const auto lower = to_lower_copy(value);
    if (lower == "disallow") return yv::configuration::PrereleaseMode::Disallow;
    if (lower == "allow") return yv::configuration::PrereleaseMode::Allow;
    if (lower == "if-necessary") return yv::configuration::PrereleaseMode::IfNecessary;
    if (lower == "explicit") return yv::configuration::PrereleaseMode::Explicit;
    if (lower == "if-necessary-or-explicit") {
        return yv::configuration::PrereleaseMode::IfNecessaryOrExplicit;
    }
    return std::nullopt;
}

std::optional<yv::configuration::ForkStrategy> parse_fork_strategy(std::string_view value) {
    const auto lower = to_lower_copy(value);
    if (lower == "fewest") return yv::configuration::ForkStrategy::Fewest;
    if (lower == "requires-python") return yv::configuration::ForkStrategy::RequiresPython;
    return std::nullopt;
}

std::optional<yv::configuration::LinkMode> parse_link_mode(std::string_view value) {
    const auto lower = to_lower_copy(value);
    if (lower == "clone") return yv::configuration::LinkMode::Clone;
    if (lower == "copy") return yv::configuration::LinkMode::Copy;
    if (lower == "hardlink") return yv::configuration::LinkMode::Hardlink;
    if (lower == "symlink") return yv::configuration::LinkMode::Symlink;
    return std::nullopt;
}

Options Options::relative_to(const std::filesystem::path& root_dir) const {
    if (root_dir.empty()) return *this;
    Options out = *this;
    out.find_links = resolve_vec_paths(find_links, root_dir);
    if (out.cache_dir.has_value()) {
        out.cache_dir = resolve_path_or_file_url(*out.cache_dir, root_dir);
    }
    if (out.pip.has_value()) {
        out.pip->find_links = resolve_vec_paths(out.pip->find_links, root_dir);
        if (out.pip->cache_dir.has_value()) {
            out.pip->cache_dir = resolve_path_or_file_url(*out.pip->cache_dir, root_dir);
        }
    }
    return out;
}

ResolvedSettings ResolvedSettings::resolve(const Options& cli_opts,
                                           const std::optional<FilesystemOptions>& fs_opts) {
    Options env_opts = Options::from_env();
    Options fs = fs_opts.has_value() ? fs_opts->options : Options{};
    return combine(cli_opts, env_opts, fs);
}

} // namespace yv::settings
