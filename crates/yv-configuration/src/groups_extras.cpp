#include "yv/configuration/groups_extras.hpp"

#include <algorithm>
#include <charconv>

namespace yv::configuration {

// ============================================================
// PackageNameSpecifier / PackageNameSpecifiers
// ============================================================

PackageNameSpecifier PackageNameSpecifier::parse(std::string_view s) {
    if (s == ":all:") return PackageNameSpecifier::all();
    if (s == ":none:") return PackageNameSpecifier::none();
    return PackageNameSpecifier::from_package(yv::PackageName::parse(s));
}

std::optional<PackageNameSpecifier> PackageNameSpecifier::try_parse(std::string_view s) noexcept {
    if (s == ":all:") return PackageNameSpecifier::all();
    if (s == ":none:") return PackageNameSpecifier::none();
    if (auto pkg = yv::PackageName::try_parse(s)) {
        return PackageNameSpecifier::from_package(std::move(*pkg));
    }
    return std::nullopt;
}

PackageNameSpecifiers PackageNameSpecifiers::from_specifiers(
    const std::vector<PackageNameSpecifier>& specifiers) {
    std::vector<yv::PackageName> packages;
    bool all = false;
    for (const auto& spec : specifiers) {
        switch (spec.kind) {
            case PackageNameSpecifier::Kind::None:
                packages.clear();
                all = false;
                break;
            case PackageNameSpecifier::Kind::All:
                all = true;
                break;
            case PackageNameSpecifier::Kind::Package:
                packages.push_back(spec.package);
                break;
        }
    }
    if (all) return PackageNameSpecifiers::all();
    if (packages.empty()) return PackageNameSpecifiers::none();
    return PackageNameSpecifiers{PackageNameSpecifiers::Kind::Packages, std::move(packages)};
}

// ============================================================
// TrustedHost
// ============================================================

TrustedHost TrustedHost::parse(std::string_view s) {
    if (s == "*") {
        return TrustedHost::wildcard();
    }

    std::optional<std::string> scheme;
    if (s.starts_with("https://")) {
        scheme = "https";
        s.remove_prefix(8);
    } else if (s.starts_with("http://")) {
        scheme = "http";
        s.remove_prefix(7);
    }

    std::string_view host_part = s;
    std::string_view port_part;
    const auto colon = s.find(':');
    if (colon != std::string_view::npos) {
        host_part = s.substr(0, colon);
        port_part = s.substr(colon + 1);
    }

    const auto slash = host_part.find('/');
    if (slash != std::string_view::npos) {
        host_part = host_part.substr(0, slash);
    }

    if (host_part.empty()) {
        throw TrustedHostError(TrustedHostError::Kind::MissingHost, std::string(s));
    }

    std::optional<std::uint16_t> port;
    if (colon != std::string_view::npos) {
        const auto pslash = port_part.find('/');
        const auto port_view =
            pslash != std::string_view::npos ? port_part.substr(0, pslash) : port_part;
        std::uint32_t parsed = 0;
        const auto* begin = port_view.data();
        const auto* end = port_view.data() + port_view.size();
        if (port_view.empty() || *begin == '-' || *begin == '+') {
            throw TrustedHostError(TrustedHostError::Kind::InvalidPort, std::string(s));
        }
        const auto res = std::from_chars(begin, end, parsed);
        if (res.ec != std::errc{} || res.ptr != end || parsed > 65535u) {
            throw TrustedHostError(TrustedHostError::Kind::InvalidPort, std::string(s));
        }
        port = static_cast<std::uint16_t>(parsed);
    }

    return TrustedHost::make_host(std::move(scheme), std::string(host_part), port);
}

bool TrustedHost::matches_parts(std::string_view url_scheme,
                                std::string_view url_host,
                                std::optional<std::uint16_t> url_port) const noexcept {
    if (kind == Kind::Wildcard) {
        return true;
    }
    if (scheme.has_value() && *scheme != url_scheme) {
        return false;
    }
    if (port.has_value() && url_port != *port) {
        return false;
    }
    return host == url_host;
}

bool TrustedHost::matches(const yv::DisplaySafeUrl& url) const {
    if (kind == Kind::Wildcard) return true;
    const auto url_scheme = url.scheme();
    const auto url_host = url.host_str();
    if (!url_host.has_value()) return false;
    return matches_parts(url_scheme, *url_host, url.port());
}

std::string TrustedHost::to_string() const {
    if (kind == Kind::Wildcard) return "*";
    std::string out;
    if (scheme.has_value()) {
        out += *scheme;
        out += "://";
    }
    out += host;
    if (port.has_value()) {
        out += ":";
        out += std::to_string(*port);
    }
    return out;
}

// ============================================================
// ProxyUrl
// ============================================================

ProxyUrl ProxyUrl::parse(std::string_view url) {
    const auto scheme_end = url.find("://");
    const auto scheme = scheme_end != std::string_view::npos
                            ? std::string(url.substr(0, scheme_end))
                            : std::string();
    if (scheme == "http") {
        return ProxyUrl(std::string(url), std::nullopt);
    }
    if (scheme == "https") {
        return ProxyUrl(std::nullopt, std::string(url));
    }
    throw ProxyUrlError("Expected scheme to be `http` or `https`, got `" + scheme + "`");
}

ProxyUrl::ProxyUrl(std::string url) : ProxyUrl(parse(url)) {}

std::optional<std::string> ProxyUrl::for_kind(ProxyUrlKind kind) const noexcept {
    switch (kind) {
        case ProxyUrlKind::Http:  return http;
        case ProxyUrlKind::Https: return https;
    }
    return std::nullopt;
}

// ============================================================
// ExtrasSpecification
// ============================================================

bool IncludeExtras::contains(const yv::ExtraName& extra) const noexcept {
    if (kind == Kind::All) return true;
    return std::find(extras.begin(), extras.end(), extra) != extras.end();
}

ExtrasSpecification ExtrasSpecification::from_history(ExtrasSpecificationHistory history) {
    auto final_history = history;
    auto include_list = history.extra;
    include_list.insert(include_list.end(), history.only_extra.begin(), history.only_extra.end());

    const bool only_extras = !history.only_extra.empty();
    const bool default_extras = !history.no_default_extras && !only_extras;

    IncludeExtras include;
    if (history.all_extras) {
        include = IncludeExtras::all();
    } else if (default_extras) {
        if (history.defaults.is_all()) {
            include = IncludeExtras::all();
        } else {
            include_list.insert(include_list.end(),
                                history.defaults.extras().begin(),
                                history.defaults.extras().end());
            include = IncludeExtras::some(std::move(include_list));
        }
    } else {
        include = IncludeExtras::some(std::move(include_list));
    }

    ExtrasSpecification spec;
    spec.include_ = std::move(include);
    spec.exclude_ = std::move(history.no_extra);
    spec.only_extras_ = only_extras;
    spec.history_ = std::move(final_history);
    return spec;
}

ExtrasSpecification ExtrasSpecification::from_args(std::vector<yv::ExtraName> extra,
                                                   std::vector<yv::ExtraName> no_extra,
                                                   bool no_default_extras,
                                                   std::vector<yv::ExtraName> only_extra,
                                                   bool all_extras) {
    ExtrasSpecificationHistory h;
    h.extra = std::move(extra);
    h.no_extra = std::move(no_extra);
    h.no_default_extras = no_default_extras;
    h.only_extra = std::move(only_extra);
    h.all_extras = all_extras;
    h.defaults = yv::DefaultExtras::list({});
    return from_history(std::move(h));
}

ExtrasSpecification ExtrasSpecification::from_extra(std::vector<yv::ExtraName> extra) {
    ExtrasSpecificationHistory h;
    h.extra = std::move(extra);
    return from_history(std::move(h));
}

ExtrasSpecification ExtrasSpecification::from_all_extras() {
    ExtrasSpecificationHistory h;
    h.all_extras = true;
    return from_history(std::move(h));
}

ExtrasSpecification ExtrasSpecification::with_defaults(const yv::DefaultExtras& defaults) const {
    auto h = history_;
    h.defaults = defaults;
    return from_history(std::move(h));
}

bool ExtrasSpecification::contains(const yv::ExtraName& extra) const noexcept {
    if (std::find(exclude_.begin(), exclude_.end(), extra) != exclude_.end()) return false;
    return include_.contains(extra);
}

std::vector<yv::ExtraName> ExtrasSpecification::extra_names(
    const std::vector<yv::ExtraName>& all_names) const {
    std::vector<yv::ExtraName> out;
    for (const auto& name : all_names) {
        if (contains(name)) out.push_back(name);
    }
    return out;
}

std::vector<yv::ExtraName> ExtrasSpecification::explicit_names() const {
    std::vector<yv::ExtraName> out;
    out.insert(out.end(), history_.extra.begin(), history_.extra.end());
    out.insert(out.end(), history_.no_extra.begin(), history_.no_extra.end());
    out.insert(out.end(), history_.only_extra.begin(), history_.only_extra.end());
    return out;
}

bool ExtrasSpecification::is_empty() const noexcept {
    return prod() && exclude_.empty() && include_.is_empty();
}

std::vector<std::string> ExtrasSpecificationHistory::as_flags_pretty() const {
    std::vector<std::string> flags;
    if (!extra.empty()) flags.emplace_back("--extra");
    if (!no_extra.empty()) flags.emplace_back("--no-extra");
    if (!only_extra.empty()) flags.emplace_back("--only-extra");
    if (all_extras) flags.emplace_back("--all-extras");
    if (no_default_extras) flags.emplace_back("--no-default-extras");
    return flags;
}

} // namespace yv::configuration
