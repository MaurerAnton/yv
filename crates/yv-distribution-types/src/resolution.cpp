#include "yv/distribution_types/resolution.hpp"

#include <sstream>

#include <nlohmann/json.hpp>

namespace yv::dist {

// ============================================================
// ConfigSettings
// ============================================================

void ConfigSettings::insert(std::string key, std::string value) {
    settings_[std::move(key)].push_back(std::move(value));
}

void ConfigSettings::set(std::string key, std::vector<std::string> values) {
    settings_[std::move(key)] = std::move(values);
}

const std::vector<std::string>& ConfigSettings::get(const std::string& key) const {
    static const std::vector<std::string> empty;
    auto it = settings_.find(key);
    return it != settings_.end() ? it->second : empty;
}

std::optional<std::string> ConfigSettings::get_last(const std::string& key) const {
    auto it = settings_.find(key);
    if (it == settings_.end() || it->second.empty()) {
        return std::nullopt;
    }
    return it->second.back();
}

ConfigSettings ConfigSettings::parse_arg(std::string_view key_value) {
    ConfigSettings out;
    auto eq = key_value.find('=');
    if (eq == std::string_view::npos) {
        if (!key_value.empty()) {
            out.insert(std::string(key_value), "");
        }
        return out;
    }
    out.insert(std::string(key_value.substr(0, eq)),
               std::string(key_value.substr(eq + 1)));
    return out;
}

ConfigSettings ConfigSettings::from_json(const std::string& json_str) {
    ConfigSettings out;
    if (json_str.empty()) {
        return out;
    }
    auto j = nlohmann::json::parse(json_str);
    if (!j.is_object()) {
        return out;
    }
    for (const auto& [key, val] : j.items()) {
        if (val.is_string()) {
            out.insert(key, val.get<std::string>());
        } else if (val.is_array()) {
            std::vector<std::string> vals;
            for (const auto& elem : val) {
                if (elem.is_string()) {
                    vals.push_back(elem.get<std::string>());
                } else {
                    vals.push_back(elem.dump());
                }
            }
            out.set(key, std::move(vals));
        } else {
            out.insert(key, val.dump());
        }
    }
    return out;
}

std::string ConfigSettings::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    for (const auto& [key, vals] : settings_) {
        j[key] = vals;
    }
    return j.dump();
}

// ============================================================
// RequiresPython
// ============================================================

RequiresPython::RequiresPython(std::string spec)
    : spec_raw_(std::move(spec)) {
    try {
        spec_ = yv::VersionSpecifiers::parse(spec_raw_);
    } catch (...) {
        spec_ = yv::VersionSpecifiers::empty();
    }
}

RequiresPython::RequiresPython(yv::VersionSpecifiers spec)
    : spec_(spec), spec_raw_(spec.to_string()) {}

std::optional<RequiresPython> RequiresPython::try_from_str(std::string_view s) {
    std::string trimmed(s);
    while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t')) {
        trimmed.erase(trimmed.begin());
    }
    while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '\t')) {
        trimmed.pop_back();
    }
    if (trimmed.empty()) {
        return std::nullopt;
    }
    try {
        return RequiresPython(trimmed);
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<yv::Version> RequiresPython::lower_bound() const {
    if (spec_.is_empty()) {
        return std::nullopt;
    }
    auto bounds = spec_.to_bounds();
    if (bounds.lower.has_value()) {
        return bounds.lower;
    }
    auto ranges = range();
    if (auto bound_interval = ranges.bounding_range(); bound_interval.has_value()) {
        if (bound_interval->lower.is_included() || bound_interval->lower.is_excluded()) {
            return bound_interval->lower.version;
        }
    }
    return std::nullopt;
}

yv::VersionRanges RequiresPython::range() const {
    if (spec_.is_empty()) {
        return yv::VersionRanges::full();
    }
    return yv::VersionRanges::from_specifiers(spec_);
}

bool RequiresPython::is_contained_by(const RequiresPython& other) const {
    if (other.spec_.is_empty()) {
        return true;
    }
    if (spec_.is_empty()) {
        return other.spec_.is_empty();
    }
    return range().is_subset(other.range());
}

RequiresPython RequiresPython::narrow(const RequiresPython& other) const {
    if (spec_.is_empty()) return other;
    if (other.spec_.is_empty()) return *this;
    auto intersected = range().intersection(other.range());
    return RequiresPython(intersected.to_specifiers());
}

RequiresPython RequiresPython::simplify() const {
    if (spec_.is_empty()) return *this;
    return RequiresPython(range().to_specifiers().simplify());
}

yv::MarkerTree RequiresPython::marker_tree() const {
    // Каждый спецификатор отображается в версионное маркерное выражение
    // python_full_version <op> <ver> и объединяется конъюнкцией.
    if (spec_.is_empty()) {
        return yv::MarkerTree::always_true();
    }
    yv::MarkerTree tree = yv::MarkerTree::always_true();
    for (const auto& sp : spec_) {
        auto expr = yv::MarkerExpression::make_version(
            yv::MarkerValueVersion::PythonFullVersion, sp);
        tree.and_with(yv::MarkerTree::expression(expr));
    }
    return tree;
}

bool RequiresPython::is_satisfied_by(std::string_view python_version) const {
    if (spec_.is_empty()) {
        return true;
    }
    try {
        auto ver = yv::Version::parse(std::string(python_version));
        if (auto* v = std::get_if<yv::Version>(&ver)) {
            return spec_.contains(*v);
        }
        return true;
    } catch (...) {
        return true;
    }
}

bool RequiresPython::is_satisfied_by(const yv::Version& python_version) const {
    if (spec_.is_empty()) return true;
    return spec_.contains(python_version);
}

// ============================================================
// RequirementSource
// ============================================================

RequirementSource RequirementSource::registry(std::string source,
                                              std::optional<IndexName> index) {
    RequirementSource rs;
    rs.kind_ = Kind::Registry;
    rs.data_ = RequirementSourceRegistry{std::move(index), std::move(source)};
    return rs;
}

RequirementSource RequirementSource::url(std::string url_val,
                                         std::optional<std::string> subdirectory) {
    RequirementSource rs;
    rs.kind_ = Kind::Url;
    rs.data_ = RequirementSourceUrl{std::move(url_val), std::move(subdirectory)};
    return rs;
}

RequirementSource RequirementSource::git(yv::git::GitUrl url_val,
                                         std::optional<std::string> subdirectory) {
    RequirementSource rs;
    rs.kind_ = Kind::Git;
    rs.data_ = RequirementSourceGit{std::move(url_val), std::move(subdirectory)};
    return rs;
}

RequirementSource RequirementSource::path(std::filesystem::path path_val,
                                          std::optional<std::string> subdirectory) {
    RequirementSource rs;
    rs.kind_ = Kind::Path;
    rs.data_ = RequirementSourcePath{std::move(path_val), std::move(subdirectory), false, false};
    return rs;
}

RequirementSource RequirementSource::directory(std::filesystem::path path_val,
                                               bool editable,
                                               std::optional<std::string> subdirectory) {
    RequirementSource rs;
    rs.kind_ = Kind::Directory;
    rs.data_ = RequirementSourcePath{std::move(path_val), std::move(subdirectory), editable, true};
    return rs;
}

std::optional<RequirementSourceRegistry> RequirementSource::as_registry() const {
    if (auto* r = std::get_if<RequirementSourceRegistry>(&data_)) return *r;
    return std::nullopt;
}

std::optional<RequirementSourceUrl> RequirementSource::as_url() const {
    if (auto* u = std::get_if<RequirementSourceUrl>(&data_)) return *u;
    return std::nullopt;
}

std::optional<RequirementSourceGit> RequirementSource::as_git() const {
    if (auto* g = std::get_if<RequirementSourceGit>(&data_)) return *g;
    return std::nullopt;
}

std::optional<RequirementSourcePath> RequirementSource::as_path() const {
    if (auto* p = std::get_if<RequirementSourcePath>(&data_)) return *p;
    return std::nullopt;
}

bool RequirementSource::is_editable() const noexcept {
    if (auto* p = std::get_if<RequirementSourcePath>(&data_)) {
        return p->editable;
    }
    return false;
}

std::optional<std::string> RequirementSource::subdirectory() const {
    if (auto* u = std::get_if<RequirementSourceUrl>(&data_)) return u->subdirectory;
    if (auto* g = std::get_if<RequirementSourceGit>(&data_)) return g->subdirectory;
    if (auto* p = std::get_if<RequirementSourcePath>(&data_)) return p->subdirectory;
    return std::nullopt;
}

std::string RequirementSource::to_string() const {
    switch (kind_) {
        case Kind::Registry: {
            const auto& r = std::get<RequirementSourceRegistry>(data_);
            if (r.source.empty()) return "registry";
            return r.source;
        }
        case Kind::Url: {
            return std::get<RequirementSourceUrl>(data_).url;
        }
        case Kind::Git: {
            return std::get<RequirementSourceGit>(data_).url.to_string();
        }
        case Kind::Path:
        case Kind::Directory: {
            const auto& p = std::get<RequirementSourcePath>(data_);
            return p.path_value.string();
        }
    }
    return "registry";
}

// ============================================================
// Requirement
// ============================================================

std::string Requirement::to_string() const {
    if (!raw_str.empty()) {
        return raw_str;
    }
    std::string s = requirement.to_string();
    if (!source.is_registry()) {
        s += " @ " + source.to_string();
    }
    return s;
}

// ============================================================
// Resolution
// ============================================================

void Resolution::add_package(PackageId id, Dist dist) {
    resolved_[id] = ResolvedDist(dist);
    packages_.emplace(std::move(id), std::move(dist));
}

void Resolution::add_requirement(const Requirement& req) {
    requirements_.push_back(req);
}

void Resolution::add_distribution(PackageId id, ResolvedDist dist) {
    resolved_[id] = std::move(dist);
    if (resolved_[id].is_installable()) {
        packages_.emplace(id, resolved_[id].as_installable());
    }
}

void Resolution::add_distribution(PackageId id, Dist dist) {
    ResolvedDist rd(dist);
    packages_.emplace(id, dist);
    resolved_.emplace(std::move(id), std::move(rd));
}

bool Resolution::contains(const PackageId& id) const {
    return packages_.find(id) != packages_.end() ||
           resolved_.find(id) != resolved_.end();
}

const Dist& Resolution::get(const PackageId& id) const {
    return packages_.at(id);
}

const ResolvedDist& Resolution::resolved(const PackageId& id) const {
    return resolved_.at(id);
}

std::vector<ResolvedDist> Resolution::distributions() const {
    std::vector<ResolvedDist> out;
    out.reserve(resolved_.size());
    for (const auto& [_, rd] : resolved_) {
        out.push_back(rd);
    }
    return out;
}

} // namespace yv::dist
