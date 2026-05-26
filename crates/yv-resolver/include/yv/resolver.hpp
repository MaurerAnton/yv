#pragma once

#include <algorithm>
#include <any>
#include <chrono>
#include <compare>
#include <concepts>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

namespace yv {

// ============================================================
// Simple Result type (C++20-compatible alternative to std::expected)
// ============================================================
template<typename T, typename E>
class Result {
public:
    Result(T value) : value_(std::move(value)), has_value_(true) {}
    Result(E error) : error_(std::move(error)), has_value_(false) {}
    bool has_value() const { return has_value_; }
    explicit operator bool() const { return has_value_; }
    T& value() { if (!has_value_) throw std::runtime_error("Result has no value"); return value_; }
    const T& value() const { if (!has_value_) throw std::runtime_error("Result has no value"); return value_; }
    E& error() { if (has_value_) throw std::runtime_error("Result has no error"); return error_; }
    const E& error() const { if (has_value_) throw std::runtime_error("Result has no error"); return error_; }
    T value_or(T default_val) const { return has_value_ ? value_ : std::move(default_val); }
private:
    T value_{};
    E error_{};
    bool has_value_;
};

template<typename E>
class Result<void, E> {
public:
    Result() : has_value_(true) {}
    Result(E error) : error_(std::move(error)), has_value_(false) {}
    bool has_value() const { return has_value_; }
    explicit operator bool() const { return has_value_; }
    E& error() { return error_; }
    const E& error() const { return error_; }
private:
    E error_;
    bool has_value_;
};

// ============================================================
// Forward declarations
// ============================================================
class PackageName;
class Version;
class VersionSpecifiers;
class ExtraName;
class GroupName;
class MarkerTree;

// ============================================================
// PackageName - A normalized Python package name
// ============================================================
class PackageName {
public:
    explicit PackageName(std::string name) : name_(std::move(name)) {}
    PackageName() = default;
    const std::string& str() const { return name_; }
    auto operator<=>(const PackageName&) const = default;
    bool operator==(const PackageName&) const = default;
    struct Hash { size_t operator()(const PackageName& p) const { return std::hash<std::string>{}(p.name_); } };
private:
    std::string name_;
};

// ============================================================
// Version - A PEP 440 version
// ============================================================
class Version {
public:
    Version() = default;
    explicit Version(std::string v) : repr_(std::move(v)) {}
    const std::string& str() const { return repr_; }
    auto operator<=>(const Version&) const = default;
    bool operator==(const Version&) const = default;
    bool is_stable() const;
    bool is_local() const;
    static Version min_version();
    struct Hash { size_t operator()(const Version& v) const { return std::hash<std::string>{}(v.repr_); } };
private:
    std::string repr_;
};

inline Version Version::min_version() { return Version("0"); }
inline bool Version::is_stable() const {
    // Simplification: versions not containing 'a'/'b'/'rc'/'dev' are stable
    for (char c : repr_) {
        if (c == 'a' || c == 'b') return false;
    }
    return repr_.find("rc") == std::string::npos && repr_.find("dev") == std::string::npos;
}
inline bool Version::is_local() const { return repr_.find('+') != std::string::npos; }

// ============================================================
// VersionSpecifiers - PEP 440 version specifier set
// ============================================================
class VersionSpecifiers {
public:
    VersionSpecifiers() = default;
    explicit VersionSpecifiers(std::string spec) : spec_(std::move(spec)) {}
    const std::string& str() const { return spec_; }
    bool contains(const Version& v) const;
    bool is_empty() const { return spec_.empty(); }
    static VersionSpecifiers any();
private:
    std::string spec_;
};

inline VersionSpecifiers VersionSpecifiers::any() { return VersionSpecifiers(">=0"); }
inline bool VersionSpecifiers::contains(const Version&) const {
    // Simplified: assume spec_ is compatible
    return !spec_.empty();
}

// ============================================================
// ExtraName / GroupName
// ============================================================
class ExtraName {
public:
    explicit ExtraName(std::string n) : name_(std::move(n)) {}
    const std::string& str() const { return name_; }
    auto operator<=>(const ExtraName&) const = default;
    struct Hash { size_t operator()(const ExtraName& e) const { return std::hash<std::string>{}(e.name_); } };
private:
    std::string name_;
};

class GroupName {
public:
    explicit GroupName(std::string n) : name_(std::move(n)) {}
    const std::string& str() const { return name_; }
    auto operator<=>(const GroupName&) const = default;
    struct Hash { size_t operator()(const GroupName& g) const { return std::hash<std::string>{}(g.name_); } };
private:
    std::string name_;
};

// ============================================================
// MarkerTree - PEP 508 marker expression tree
// ============================================================
class MarkerTree {
public:
    MarkerTree() : is_true_(true) {}
    explicit MarkerTree(std::string expr) : expr_(std::move(expr)), is_true_(false) {}
    bool is_true() const { return is_true_; }
    const std::string& expression() const { return expr_; }
    std::optional<std::string> contents() const { return is_true_ ? std::nullopt : std::optional(expr_); }
    bool operator==(const MarkerTree& other) const { return is_true_ == other.is_true_ && expr_ == other.expr_; }
    auto operator<=>(const MarkerTree& other) const = default;
    static MarkerTree TRUE;
private:
    std::string expr_;
    bool is_true_;
};

inline MarkerTree MarkerTree::TRUE = MarkerTree();

// ============================================================
// PubGrubPackage - package representation for PubGrub solver
// ============================================================
enum class PubGrubPython { Installed, Target };

enum class PubGrubPackageKind {
    Root, Python, System, Package, Extra, Group, Marker
};

class PubGrubPackage {
public:
    struct RootData { std::optional<PackageName> project; bool operator==(const RootData&) const = default; };
    struct PythonData { PubGrubPython which; bool operator==(const PythonData&) const = default; };
    struct SystemData { PackageName name; bool operator==(const SystemData&) const = default; };
    struct PackageData { PackageName name; std::optional<ExtraName> extra; std::optional<GroupName> group; MarkerTree marker; bool operator==(const PackageData&) const = default; };
    struct ExtraData { PackageName name; ExtraName extra; MarkerTree marker; bool operator==(const ExtraData&) const = default; };
    struct GroupData { PackageName name; GroupName group; MarkerTree marker; bool operator==(const GroupData&) const = default; };
    struct MarkerData { PackageName name; MarkerTree marker; bool operator==(const MarkerData&) const = default; };

    using Inner = std::variant<RootData, PythonData, SystemData, PackageData, ExtraData, GroupData, MarkerData>;

    PubGrubPackage() : inner_(RootData{std::nullopt}) {}
    explicit PubGrubPackage(Inner inner) : inner_(std::move(inner)) {}

    static PubGrubPackage root(std::optional<PackageName> project = std::nullopt) {
        return PubGrubPackage(RootData{std::move(project)});
    }
    static PubGrubPackage python(PubGrubPython which) { return PubGrubPackage(PythonData{which}); }
    static PubGrubPackage system(PackageName name) { return PubGrubPackage(SystemData{std::move(name)}); }
    static PubGrubPackage package(PackageName name, std::optional<ExtraName> extra = std::nullopt,
                                   std::optional<GroupName> group = std::nullopt, MarkerTree marker = MarkerTree::TRUE) {
        return PubGrubPackage(PackageData{std::move(name), std::move(extra), std::move(group), std::move(marker)});
    }
    static PubGrubPackage extra(PackageName name, ExtraName extra, MarkerTree marker = MarkerTree::TRUE) {
        return PubGrubPackage(ExtraData{std::move(name), std::move(extra), std::move(marker)});
    }
    static PubGrubPackage group(PackageName name, GroupName grp, MarkerTree marker = MarkerTree::TRUE) {
        return PubGrubPackage(GroupData{std::move(name), std::move(grp), std::move(marker)});
    }
    static PubGrubPackage marker(PackageName name, MarkerTree marker) {
        return PubGrubPackage(MarkerData{std::move(name), std::move(marker)});
    }

    const Inner& inner() const { return inner_; }
    PubGrubPackageKind kind() const;

    std::optional<std::reference_wrapper<const PackageName>> name() const;
    std::optional<std::reference_wrapper<const PackageName>> name_no_root() const;
    std::optional<std::reference_wrapper<const ExtraName>> extra() const;
    std::optional<std::reference_wrapper<const GroupName>> group() const;
    MarkerTree marker() const;
    bool is_root() const;
    bool is_proxy() const;
    bool is_base() const;
    std::optional<PubGrubPackage> base_package() const;

    std::string to_string() const;
    bool operator==(const PubGrubPackage& other) const { return inner_ == other.inner_; }

    struct Hash { size_t operator()(const PubGrubPackage&) const; };

private:
    Inner inner_;
};

// ============================================================
// PubGrubDependency - an edge in the dependency graph
// ============================================================
enum class DependencySourceKind { Unspecified, Url, ExplicitIndex };

class DependencySource {
public:
    static DependencySource unspecified() { return DependencySource{DependencySourceKind::Unspecified, ""}; }
    static DependencySource url(std::string url) { return DependencySource{DependencySourceKind::Url, std::move(url)}; }
    static DependencySource explicit_index(std::string idx) { return DependencySource{DependencySourceKind::ExplicitIndex, std::move(idx)}; }
    DependencySourceKind kind() const { return kind_; }
    const std::string& data() const { return data_; }
    bool is_unspecified() const { return kind_ == DependencySourceKind::Unspecified; }
private:
    DependencySource(DependencySourceKind k, std::string d) : kind_(k), data_(std::move(d)) {}
    DependencySourceKind kind_;
    std::string data_;
};

// ============================================================
// Range<Version> - version range used by PubGrub
// ============================================================
class VersionRange {
public:
    VersionRange() : lower_(""), upper_(""), include_lower_(true), include_upper_(true) {}

    static VersionRange full() { return VersionRange(); }
    static VersionRange singleton(Version v);
    static VersionRange between(Version lo, Version hi, bool incl_lo = true, bool incl_hi = true);
    static VersionRange from_version_specifiers(const VersionSpecifiers& spec);

    bool is_full() const { return lower_.str().empty() && upper_.str().empty(); }
    bool contains(const Version& v) const;
    std::optional<Version> as_singleton() const;
    bool is_singleton() const { return as_singleton().has_value(); }

    const Version& lower() const { return lower_; }
    const Version& upper() const { return upper_; }
    bool include_lower() const { return include_lower_; }
    bool include_upper() const { return include_upper_; }

    void set_lower(Version v) { lower_ = std::move(v); }
    void set_upper(Version v) { upper_ = std::move(v); }
    void set_include_lower(bool b) { include_lower_ = b; }
    void set_include_upper(bool b) { include_upper_ = b; }

    VersionRange intersection(const VersionRange& other) const;
    bool is_disjoint(const VersionRange& other) const;
    std::string to_string() const;

private:
    Version lower_;
    Version upper_;
    bool include_lower_;
    bool include_upper_;
};

// ============================================================
// PubGrubDependency record
// ============================================================
struct PubGrubDependency {
    PubGrubPackage package;
    VersionRange version;
    std::optional<PackageName> parent;
    DependencySource source;

    PubGrubDependency(PubGrubPackage pkg, VersionRange ver = VersionRange::full(),
                      std::optional<PackageName> par = std::nullopt,
                      DependencySource src = DependencySource::unspecified())
        : package(std::move(pkg)), version(std::move(ver)), parent(std::move(par)), source(std::move(src)) {}
};

// ============================================================
// Priority types for PubGrub resolution ordering
// ============================================================
enum class PriorityKind { Root, DirectUrl, Singleton, ConflictEarly, ConflictLate, Unspecified };

struct PubGrubPriority {
    PriorityKind kind;
    size_t index;

    auto operator<=>(const PubGrubPriority& other) const {
        // Higher priority = lower ordinal
        auto rank = [](PriorityKind k) -> int {
            switch (k) {
                case PriorityKind::Root: return 0;
                case PriorityKind::DirectUrl: return 1;
                case PriorityKind::Singleton: return 2;
                case PriorityKind::ConflictEarly: return 3;
                case PriorityKind::ConflictLate: return 4;
                case PriorityKind::Unspecified: return 5;
            }
            return 6;
        };
        auto r1 = rank(kind);
        auto r2 = rank(other.kind);
        if (r1 != r2) return r1 <=> r2;
        return index <=> other.index; // lower index = seen earlier = higher priority
    }
    bool operator==(const PubGrubPriority&) const = default;
};

struct PubGrubTiebreaker {
    uint32_t order;
    auto operator<=>(const PubGrubTiebreaker&) const = default;
    static PubGrubTiebreaker from(uint32_t o) { return {o}; }
};

using PubGrubPriorityPair = std::pair<PubGrubPriority, PubGrubTiebreaker>;

// ============================================================
// PubGrubPriorities - priority tracking for packages
// ============================================================
class PubGrubPriorities {
public:
    void insert(const PubGrubPackage& pkg, const VersionRange& ver, bool has_url);
    PubGrubPriorityPair get(const PubGrubPackage& pkg) const;
    bool mark_conflict_early(const PubGrubPackage& pkg);
    bool mark_conflict_late(const PubGrubPackage& pkg);

private:
    struct PackageEntry {
        PubGrubPriority priority{PriorityKind::Unspecified, 0};
        PubGrubTiebreaker tiebreaker{0};
    };
    std::unordered_map<PackageName, PubGrubPriority, PackageName::Hash> package_priorities_;
    std::unordered_map<PubGrubPackage, PubGrubTiebreaker, PubGrubPackage::Hash> virtual_tiebreakers_;
};

// ============================================================
// DependencyProvider interface (abstract)
// ============================================================
enum class UnavailableReasonKind {
    Package, Version, Offline, InvalidMetadata, RequiresPython
};

class UnavailableReason {
public:
    UnavailableReasonKind kind;
    std::string message;

    static UnavailableReason package_unavailable(const std::string& name) {
        return {UnavailableReasonKind::Package, "Package '" + name + "' is unavailable"};
    }
    static UnavailableReason version_unavailable(const std::string& msg) {
        return {UnavailableReasonKind::Version, msg};
    }
    static UnavailableReason offline() {
        return {UnavailableReasonKind::Offline, "Network unavailable"};
    }
};

class DependencyProvider {
public:
    using P = PubGrubPackage;
    using V = Version;
    using VS = VersionRange;
    using M = UnavailableReason;
    using Priority = PubGrubPriorityPair;

    virtual ~DependencyProvider() = default;

    // Get priority for a package
    virtual Priority prioritize(const P& package, const VS& range) = 0;

    // Choose the best version within the given range
    virtual std::optional<V> choose_version(const P& package, const VS& range) = 0;

    // Get dependencies for a package at a specific version
    virtual std::vector<PubGrubDependency> get_dependencies(const P& package, const V& version) = 0;
};

// ============================================================
// VersionMap - maps versions to available distributions
// ============================================================
class VersionMap {
public:
    struct VersionEntry {
        Version version;
        bool yanked = false;
        std::optional<std::string> requires_python;
        std::vector<std::string> hashes;
    };

    VersionMap() = default;
    explicit VersionMap(std::string index_url) : index_url_(std::move(index_url)) {}

    static VersionMap from_versions(const std::vector<std::string>& versions, const std::string& index_url = "");
    static VersionMap merge(const VersionMap& a, const VersionMap& b);

    void add_version(Version version, bool yanked = false);
    void add_version(VersionEntry entry);

    const std::vector<VersionEntry>& versions() const { return versions_; }
    const std::string& index_url() const { return index_url_; }
    bool empty() const { return versions_.empty(); }
    size_t size() const { return versions_.size(); }

    // Find versions within a given range
    std::vector<Version> matching_versions(const VersionRange& range) const;

    // Check if any version in the map matches the range
    bool has_any_in_range(const VersionRange& range) const;

    // Get latest stable version
    std::optional<Version> latest_stable() const;

    // Get earliest version
    std::optional<Version> earliest() const;

    // Count versions in a range
    size_t count_in_range(const VersionRange& range) const;

    // Check if a version is yanked
    bool is_yanked(const Version& version) const;

    // Filter by predicate
    VersionMap filter(std::function<bool(const VersionEntry&)> predicate) const;

    // Exclude newer
    VersionMap with_exclude_newer(std::optional<std::chrono::system_clock::time_point> cutoff) const;

private:
    std::vector<VersionEntry> versions_;
    std::string index_url_;
};

// ============================================================
// CandidateSelector - selects the best candidate version
// ============================================================
enum class ResolutionMode { Highest, Lowest, LowestDirect };
enum class PrereleaseMode { Disallow, Allow, IfNecessary };
enum class DependencyMode { Transitive, Direct };

class CandidateSelector {
public:
    CandidateSelector() = default;
    CandidateSelector(ResolutionMode resolution_mode, PrereleaseMode prerelease_mode,
                      DependencyMode dependency_mode);

    // Select the best candidate version from the given version maps
    std::optional<Version> select(
        const PackageName& package_name,
        const VersionRange& range,
        const std::vector<VersionMap>& version_maps,
        const std::optional<Version>& preferred_version,
        bool allow_prerelease = false) const;

    // Select with explicit preference list
    std::optional<Version> select_with_preferences(
        const PackageName& package_name,
        const VersionRange& range,
        const std::vector<VersionMap>& version_maps,
        const std::vector<Version>& preferences,
        bool allow_prerelease = false) const;

    ResolutionMode resolution_mode() const { return resolution_mode_; }
    PrereleaseMode prerelease_mode() const { return prerelease_mode_; }
    DependencyMode dependency_mode() const { return dependency_mode_; }

private:
    ResolutionMode resolution_mode_ = ResolutionMode::Highest;
    PrereleaseMode prerelease_mode_ = PrereleaseMode::Disallow;
    DependencyMode dependency_mode_ = DependencyMode::Transitive;
};

// ============================================================
// Manifest - the set of requirements to resolve
// ============================================================
struct Requirement {
    PackageName name;
    VersionSpecifiers specifiers;
    std::optional<std::string> url;
    std::vector<ExtraName> extras;
    std::vector<GroupName> groups;
    MarkerTree marker;
    bool editable = false;

    Requirement(PackageName n, VersionSpecifiers s = VersionSpecifiers::any(),
                std::optional<std::string> u = std::nullopt)
        : name(std::move(n)), specifiers(std::move(s)), url(std::move(u)) {}
};

class Manifest {
public:
    Manifest() = default;

    static Manifest simple(std::vector<Requirement> requirements) {
        Manifest m;
        m.requirements_ = std::move(requirements);
        return m;
    }

    const std::vector<Requirement>& requirements() const { return requirements_; }
    const std::vector<Requirement>& constraints() const { return constraints_; }
    const std::vector<Requirement>& overrides() const { return overrides_; }
    const std::optional<PackageName>& project() const { return project_; }
    const std::set<PackageName>& workspace_members() const { return workspace_members_; }

    void add_requirement(Requirement req) { requirements_.push_back(std::move(req)); }
    void add_constraint(Requirement c) { constraints_.push_back(std::move(c)); }
    void add_override(Requirement o) { overrides_.push_back(std::move(o)); }
    void set_project(PackageName name) { project_ = std::move(name); }
    void add_workspace_member(PackageName name) { workspace_members_.insert(std::move(name)); }

    // Get user-facing requirements per environment
    std::vector<Requirement> user_requirements() const;

private:
    std::vector<Requirement> requirements_;
    std::vector<Requirement> constraints_;
    std::vector<Requirement> overrides_;
    std::optional<PackageName> project_;
    std::set<PackageName> workspace_members_;
};

// ============================================================
// Options - resolver configuration
// ============================================================
enum class ForkStrategy { Fewest, RequiresPython };

struct Options {
    ResolutionMode resolution_mode = ResolutionMode::Highest;
    PrereleaseMode prerelease_mode = PrereleaseMode::Disallow;
    DependencyMode dependency_mode = DependencyMode::Transitive;
    ForkStrategy fork_strategy = ForkStrategy::Fewest;
    bool exclude_newer = false;
    bool require_hashes = false;
};

// ============================================================
// ResolverEnvironment - describes a single resolution fork
// ============================================================
class ResolverEnvironment {
public:
    ResolverEnvironment() = default;

    static ResolverEnvironment universal() { return ResolverEnvironment(); }
    static ResolverEnvironment specific(std::string python_version, std::string platform);

    bool is_universal() const { return python_version_.empty(); }
    const std::string& python_version() const { return python_version_; }
    const std::string& platform() const { return platform_; }

    std::string to_string() const;

    bool operator==(const ResolverEnvironment&) const = default;
    struct Hash { size_t operator()(const ResolverEnvironment& e) const; };

private:
    ResolverEnvironment(std::string py, std::string plat)
        : python_version_(std::move(py)), platform_(std::move(plat)) {}
    std::string python_version_;
    std::string platform_;
};

// ============================================================
// Resolution - output of solving one fork
// ============================================================
struct ResolutionNode {
    PubGrubPackage package;
    Version version;
};

struct ResolutionEdge {
    std::optional<PackageName> from;
    Version from_version;
    std::optional<ExtraName> from_extra;
    std::optional<GroupName> from_group;
    PackageName to;
    Version to_version;
    std::optional<ExtraName> to_extra;
    std::optional<GroupName> to_group;
    MarkerTree marker;
};

struct Resolution {
    std::unordered_map<PubGrubPackage, Version, PubGrubPackage::Hash> nodes;
    std::vector<ResolutionEdge> edges;
    ResolverEnvironment env;

    void add_node(PubGrubPackage pkg, Version ver);
    bool contains(const PubGrubPackage& pkg) const;
    std::optional<Version> get(const PubGrubPackage& pkg) const;
};

// ============================================================
// ResolverOutput - final resolution result
// ============================================================
class ResolverOutput {
public:
    ResolverOutput() = default;

    static ResolverOutput from_resolutions(std::vector<Resolution> resolutions,
                                            std::vector<Requirement> requirements,
                                            std::vector<Requirement> constraints,
                                            std::vector<Requirement> overrides,
                                            Options options);

    const std::vector<Resolution>& resolutions() const { return resolutions_; }
    const std::vector<Requirement>& requirements() const { return requirements_; }
    const std::vector<Requirement>& constraints() const { return constraints_; }
    const std::vector<Requirement>& overrides() const { return overrides_; }
    const Options& options() const { return options_; }

    // Get all distinct packages across all resolutions
    std::set<PackageName> all_packages() const;

    // Get the version for a package in a specific resolution
    std::optional<Version> version_for(const PackageName& pkg, size_t fork_index = 0) const;

private:
    std::vector<Resolution> resolutions_;
    std::vector<Requirement> requirements_;
    std::vector<Requirement> constraints_;
    std::vector<Requirement> overrides_;
    Options options_;
};

// ============================================================
// Error types
// ============================================================
class ResolveError : public std::runtime_error {
public:
    enum class Kind {
        NoSolution,
        ConflictingUrls,
        ConflictingIndexes,
        PackageUnavailable,
        InvalidVersion,
        UnhashedPackage,
        ChannelClosed,
        Generic
    };

    ResolveError() : std::runtime_error(""), kind_(Kind::Generic) {}
    ResolveError(Kind kind, std::string message)
        : std::runtime_error(std::move(message)), kind_(kind) {}

    Kind kind() const { return kind_; }

    static ResolveError no_solution(std::string msg) { return {Kind::NoSolution, std::move(msg)}; }
    static ResolveError conflicting_urls(std::string msg) { return {Kind::ConflictingUrls, std::move(msg)}; }
    static ResolveError conflicting_indexes(std::string msg) { return {Kind::ConflictingIndexes, std::move(msg)}; }
    static ResolveError package_unavailable(std::string name) {
        return {Kind::PackageUnavailable, "Package '" + name + "' is unavailable"};
    }
    static ResolveError invalid_version(std::string msg) { return {Kind::InvalidVersion, std::move(msg)}; }
    static ResolveError unhashed_package(std::string name) {
        return {Kind::UnhashedPackage, "Unhashed package: " + name};
    }

private:
    Kind kind_;
};

// NoSolutionError carries detailed conflict information
class NoSolutionError : public ResolveError {
public:
    NoSolutionError(std::string message, std::vector<std::string> hints = {})
        : ResolveError(Kind::NoSolution, std::move(message)), hints_(std::move(hints)) {}

    const std::vector<std::string>& hints() const { return hints_; }

private:
    std::vector<std::string> hints_;
};

// ============================================================
// Lock file structures
// ============================================================
struct LockPackage {
    PackageName name;
    Version version;
    std::optional<std::string> url;
    std::vector<std::string> hashes;
    std::optional<ExtraName> extra;
    std::optional<GroupName> group;
    MarkerTree marker;
    std::vector<std::string> requires_dist;

    std::string to_string() const;
};

class Lock {
public:
    static constexpr uint32_t VERSION = 1;
    static constexpr uint32_t REVISION = 3;

    Lock() = default;

    static Lock from_resolution(const ResolverOutput& output);

    void add_package(LockPackage pkg);
    const std::vector<LockPackage>& packages() const { return packages_; }
    std::vector<LockPackage>& packages() { return packages_; }

    // Serialize to TOML-like string (simplified)
    std::string to_toml() const;

    // Serialize to JSON
    std::string to_json() const;

    // Generate a lockfile from resolution output
    static Result<Lock, std::string> generate(const ResolverOutput& output);

    // Parse a lock file from TOML string
    static Result<Lock, std::string> from_toml_string(const std::string& content);

private:
    std::vector<LockPackage> packages_;
    std::map<std::string, std::string> metadata_;
};

// ============================================================
// Resolver - the main resolution engine
// ============================================================
class Resolver {
public:
    Resolver(Manifest manifest, Options options);

    // Configure the resolver
    void set_environment(ResolverEnvironment env);

    // Run the PubGrub resolution algorithm
    // Returns the resolved output or an error
    Result<ResolverOutput, ResolveError> resolve();

    // Check if a specific package/version combination has available metadata
    bool has_package_version(const PackageName& name, const Version& version) const;

    // Access the internal state (for debugging)
    const Manifest& manifest() const { return manifest_; }
    const Options& options() const { return options_; }

    // Feed version information from external sources (package indexes)
    void add_available_versions(const PackageName& package, VersionMap versions);

    // Feed dependency information for a specific package version
    void add_dependencies(const PackageName& package, const Version& version,
                          std::vector<PubGrubDependency> deps);

private:
    // Core PubGrub algorithm implementation
    struct PubGrubState {
        // Partial solution: (package -> version) assignments made so far
        std::map<uint64_t, Version> assignments;
        // Incompatibilities: (package, version range) combinations that are rejected
        struct Incompatibility {
            uint64_t package_id;
            VersionRange range;
            std::string reason;
        };
        std::vector<Incompatibility> incompatibilities;
        // Package ID -> package mapping
        std::map<uint64_t, PubGrubPackage> package_store;
        uint64_t next_id = 0;
    };

    struct ForkState {
        PubGrubState pubgrub;
        PubGrubPriorities priorities;
        ResolverEnvironment env;
        std::optional<Version> initial_version;
        std::optional<uint64_t> initial_id;
    };

    // Resolution phases
    ResolverOutput solve();
    Result<void, ResolveError> run_unit_propagation(ForkState& state);
    std::optional<std::pair<uint64_t, VersionRange>> pick_package(const ForkState& state);
    std::optional<Version> choose_version_forked(ForkState& state, uint64_t pkg_id,
                                                   const VersionRange& range);
    void add_incompatibility(ForkState& state, uint64_t pkg_id, VersionRange range, std::string reason);
    void record_conflict(ForkState& state, uint64_t affected, std::optional<uint64_t> culprit);
    void reprioritize_conflicts(ForkState& state);

    // Manifest and configuration
    Manifest manifest_;
    Options options_;
    ResolverEnvironment env_;

    // Available package version data (from indexes)
    std::unordered_map<PackageName, VersionMap, PackageName::Hash> package_versions_;
    // Dependencies for package versions (memoized)
    std::unordered_map<PackageName,
        std::map<Version, std::vector<PubGrubDependency>, std::less<Version>>,
        PackageName::Hash> package_dependencies_;
};

// ============================================================
// Utility: extract the primary package name from a PubGrubPackage
// ============================================================
inline std::optional<PackageName> get_pubgrub_name(const PubGrubPackage& pkg) {
    auto n = pkg.name_no_root();
    if (n) return n->get();
    return std::nullopt;
}

// ============================================================
// In-memory index for tracking package metadata from indexes
// ============================================================
class InMemoryIndex {
public:
    struct PackageVersions {
        std::vector<Version> versions;
        VersionMap version_map;
    };

    void add_package(const PackageName& name, VersionMap versions);
    std::optional<std::reference_wrapper<const VersionMap>> get_versions(const PackageName& name) const;
    bool has_package(const PackageName& name) const;
    const std::unordered_map<PackageName, VersionMap, PackageName::Hash>& all() const { return packages_; }

private:
    std::unordered_map<PackageName, VersionMap, PackageName::Hash> packages_;
};

} // namespace yv

// ============================================================
// std::hash specializations
// ============================================================
template <> struct std::hash<yv::PackageName> {
    size_t operator()(const yv::PackageName& p) const { return std::hash<std::string>{}(p.str()); }
};
template <> struct std::hash<yv::Version> {
    size_t operator()(const yv::Version& v) const { return std::hash<std::string>{}(v.str()); }
};
template <> struct std::hash<yv::ResolverEnvironment> {
    size_t operator()(const yv::ResolverEnvironment& e) const {
        return std::hash<std::string>{}(e.python_version()) ^
               (std::hash<std::string>{}(e.platform()) << 1);
    }
};
template <> struct std::hash<yv::PubGrubPackage> {
    size_t operator()(const yv::PubGrubPackage& pkg) const {
        return std::hash<std::string>{}(pkg.to_string());
    }
};
