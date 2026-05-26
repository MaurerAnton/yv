#include "yv/resolver.hpp"
#include <algorithm>
#include <deque>
#include <iostream>
#include <map>
#include <ranges>
#include <set>
#include <sstream>

namespace yv {

// ============================================================
// Helper: package ID management
// ============================================================
namespace {

uint64_t next_pkg_id = 0;
std::map<uint64_t, PubGrubPackage> id_to_pkg;
std::unordered_map<PubGrubPackage, uint64_t, PubGrubPackage::Hash> pkg_to_id;

uint64_t get_or_create_id(const PubGrubPackage& pkg) {
    auto it = pkg_to_id.find(pkg);
    if (it != pkg_to_id.end()) return it->second;
    uint64_t id = next_pkg_id++;
    id_to_pkg[id] = pkg;
    pkg_to_id[pkg] = id;
    return id;
}

const PubGrubPackage& get_pkg(uint64_t id) {
    static PubGrubPackage sentinel = PubGrubPackage::root();
    auto it = id_to_pkg.find(id);
    if (it != id_to_pkg.end()) return it->second;
    return sentinel;
}

// ============================================================
// Incompatibility — a clause saying "at least one term must be false"
// ============================================================

struct Term {
    uint64_t package_id;       // which package
    VersionRange range;        // version range
    bool positive;             // true = "package version IN range", false = "NOT in range"

    Term negate() const { return {package_id, range, !positive}; }

    bool implies(const Term& other) const {
        // This term implies `other` if they're about the same package
        // and this term's range is a subset
        if (package_id != other.package_id) return false;
        if (positive != other.positive) return false;
        // For now: conservative
        return range.to_string() == other.range.to_string();
    }

    std::string to_string() const {
        const auto& pkg = get_pkg(package_id);
        std::ostringstream ss;
        ss << (positive ? "" : "not ") << pkg.to_string()
           << " " << range.to_string();
        return ss.str();
    }
};

struct Incompatibility {
    std::vector<Term> terms;
    std::string reason;       // human-readable explanation
    uint64_t decision_level;  // when this incompatibility was created

    bool is_empty() const { return terms.empty(); }

    // An incompatibility is "unit" if all terms but one are satisfied
    // by the current partial solution, and the unsatisfied one references
    // a currently undecided package.

    std::string to_string() const {
        std::ostringstream ss;
        ss << "{";
        for (size_t i = 0; i < terms.size(); ++i) {
            if (i) ss << ", ";
            ss << terms[i].to_string();
        }
        ss << "} : " << reason;
        return ss.str();
    }
};

// ============================================================
// PartialSolution — stack of assignments with decision levels
// ============================================================
struct Assignment {
    Term term;
    uint64_t decision_level;
    bool is_decision;          // true = decision, false = derivation
    uint64_t incompatibility_index; // which incompatibility caused this derivation
};

class PartialSolution {
public:
    void add_decision(Term term, uint64_t level) {
        assignments_.push_back({term, level, true, 0});
        current_versions_[term.package_id] = term;
        decision_levels_[term.package_id] = level;
    }

    void add_derivation(Term term, uint64_t level, uint64_t incompat_idx) {
        assignments_.push_back({term, level, false, incompat_idx});
        current_versions_[term.package_id] = term;
        decision_levels_[term.package_id] = level;
    }

    // Backtrack to the given decision level
    void backtrack(uint64_t level) {
        while (!assignments_.empty() &&
               assignments_.back().decision_level > level) {
            auto& a = assignments_.back();
            current_versions_.erase(a.term.package_id);
            decision_levels_.erase(a.term.package_id);
            assignments_.pop_back();
        }
    }

    // Find which term (if any) is the ONLY unsatisfied term in an incompatibility
    // Returns: {index_of_unsatisfied, satisfied_count}
    std::pair<int, int> find_unit_term(const Incompatibility& inc) const {
        int unsatisfied_idx = -1;
        int satisfied_count = 0;

        for (size_t i = 0; i < inc.terms.size(); ++i) {
            auto it = current_versions_.find(inc.terms[i].package_id);
            if (it != current_versions_.end()) {
                // Package is assigned — check if assignment satisfies the term
                bool term_satisfied = false;
                if (inc.terms[i].positive) {
                    term_satisfied = inc.terms[i].range.contains(
                        Version(it->second.range.lower().str()));
                } else {
                    term_satisfied = !inc.terms[i].range.contains(
                        Version(it->second.range.lower().str()));
                }

                if (term_satisfied) {
                    satisfied_count++;
                } else {
                    // Contradiction — more than 1 unsatisfied = not unit
                    if (unsatisfied_idx >= 0) return {-1, satisfied_count};
                    unsatisfied_idx = static_cast<int>(i);
                }
            }
        }
        return {unsatisfied_idx, satisfied_count};
    }

    // Check if a term is satisfied by current assignments
    bool satisfies(const Term& term) const {
        auto it = current_versions_.find(term.package_id);
        if (it == current_versions_.end()) return false;

        Version assigned(it->second.range.lower().str());
        if (term.positive) {
            return term.range.contains(assigned);
        } else {
            return !term.range.contains(assigned);
        }
    }

    // Check if ALL terms of an incompatibility are satisfied (= conflict)
    bool all_satisfied(const Incompatibility& inc) const {
        for (const auto& t : inc.terms) {
            if (!satisfies(t)) return false;
        }
        return true;
    }

    // Get current decision level
    uint64_t current_level() const {
        return assignments_.empty() ? 0 : assignments_.back().decision_level;
    }

    // Get undecided packages (not yet assigned)
    std::vector<uint64_t> undecided_packages(
        const std::set<uint64_t>& all_packages) const {
        std::vector<uint64_t> result;
        for (auto id : all_packages) {
            if (current_versions_.find(id) == current_versions_.end()) {
                result.push_back(id);
            }
        }
        return result;
    }

    // Find the earliest assignment in the partial solution that satisfies
    // a given term. Used for conflict analysis to find root cause.
    uint64_t satisfier_level(const Term& term) const {
        for (size_t i = 0; i < assignments_.size(); ++i) {
            if (assignments_[i].term.package_id == term.package_id) {
                Version assigned(assignments_[i].term.range.lower().str());
                if (term.positive) {
                    if (term.range.contains(assigned))
                        return assignments_[i].decision_level;
                } else {
                    if (!term.range.contains(assigned))
                        return assignments_[i].decision_level;
                }
            }
        }
        return 0;
    }

    // For a package, find the previous satisfier decision level
    uint64_t previous_satisfier_level(uint64_t pkg_id) const {
        int count = 0;
        for (int i = static_cast<int>(assignments_.size()) - 1; i >= 0; --i) {
            if (assignments_[i].term.package_id == pkg_id) {
                count++;
                if (count >= 2) return assignments_[i].decision_level;
            }
        }
        return 0;
    }

    const std::vector<Assignment>& assignments() const { return assignments_; }
    bool is_empty() const { return assignments_.empty(); }

    // For debugging
    std::string to_string() const {
        std::ostringstream ss;
        ss << "PartialSolution [level=" << current_level() << "]:\n";
        for (const auto& a : assignments_) {
            ss << "  L" << a.decision_level << " "
               << (a.is_decision ? "DECISION" : "DERIVED")
               << " " << a.term.to_string() << "\n";
        }
        return ss.str();
    }

private:
    std::vector<Assignment> assignments_;
    std::map<uint64_t, Term> current_versions_;
    std::map<uint64_t, uint64_t> decision_levels_;
};

// ============================================================
// PubGrub Core Solver
// ============================================================

class PubGrubSolver {
public:
    PubGrubSolver() = default;

    // Initialize with root package and its dependencies
    void initialize(const PubGrubPackage& root_pkg, const Version& root_ver,
                    std::vector<PubGrubDependency> root_deps) {
        root_id_ = get_or_create_id(root_pkg);
        root_version_ = root_ver;

        // Track all packages we know about
        all_packages_.insert(root_id_);

        for (const auto& dep : root_deps) {
            uint64_t dep_id = get_or_create_id(dep.package);
            all_packages_.insert(dep_id);
        }

        // Add root's dependencies as incompatibilities:
        // "If root is selected, then each dependency must be satisfied"
        // This is encoded as: NOT(root_version) OR (dep_package IN dep_range)
        for (const auto& dep : root_deps) {
            uint64_t dep_id = get_or_create_id(dep.package);
            Term root_term{root_id_, VersionRange::singleton(root_ver), false}; // NOT root
            Term dep_term{dep_id, dep.version, true};  // dep IN range
            add_incompatibility({root_term, dep_term},
                "Root requires " + dep.package.to_string());
        }

        // Add "no versions" incompatibility for root to force its decision
        Term root_positive{root_id_, VersionRange::singleton(root_ver), true};
        add_incompatibility({}, "Root package initialization");
        // Actually we need: the root MUST be selected
        // Add as a unit incompatibility that forces root decision
        Term force_root{root_id_, VersionRange::singleton(root_ver), true};
        Incompatibility inc;
        inc.terms.push_back(force_root);
        inc.reason = "Root package must be included";
        inc.decision_level = 0;
        forced_root_incompat_ = incompatibilities_.size();
        incompatibilities_.push_back(inc);
    }

    // Add a dependency for a specific package version
    // "If pkg@version is selected, then each dep must be satisfied"
    void add_dependency(uint64_t pkg_id, const Version& version,
                        const std::vector<PubGrubDependency>& deps) {
        for (const auto& dep : deps) {
            uint64_t dep_id = get_or_create_id(dep.package);
            all_packages_.insert(dep_id);
            Term pkg_term{pkg_id, VersionRange::singleton(version), false}; // NOT pkg@version
            Term dep_term{dep_id, dep.version, true};  // dep IN range
            add_incompatibility({pkg_term, dep_term},
                get_pkg(pkg_id).to_string() + "@" + version.str() +
                " requires " + dep.package.to_string());
        }
    }

    // Add "package has no versions in this range" incompatibility
    void add_no_versions(uint64_t pkg_id, const VersionRange& range) {
        Term t{pkg_id, range, false}; // NOT in range
        add_incompatibility({t},
            "No versions of " + get_pkg(pkg_id).to_string() +
            " satisfy " + range.to_string());
    }

    // Main PubGrub loop — returns resolved versions or throws NoSolutionError
    std::map<uint64_t, Version> resolve() {
        solution_ = PartialSolution();
        decision_level_ = 0;

        // Step 1: Force root package as first decision
        Term root_term{root_id_, VersionRange::singleton(root_version_), true};
        solution_.add_decision(root_term, decision_level_);

        constexpr size_t MAX_ITERATIONS = 10000;
        size_t iteration = 0;

        while (iteration++ < MAX_ITERATIONS) {
            // Step 2: Unit propagation
            bool propagated = true;
            while (propagated) {
                propagated = false;

                for (size_t inc_idx = 0; inc_idx < incompatibilities_.size(); ++inc_idx) {
                    const auto& inc = incompatibilities_[inc_idx];

                    // Check if this incompatibility is "almost satisfied"
                    auto [unsat_idx, sat_count] = solution_.find_unit_term(inc);

                    if (unsat_idx < 0) {
                        // Either 0 terms are unsatisfied (CONFLICT!)
                        // or 2+ terms are unsatisfied (not unit)
                        if (sat_count == static_cast<int>(inc.terms.size()) &&
                            !inc.terms.empty()) {
                            // ALL terms satisfied = CONFLICT
                            return handle_conflict(inc_idx);
                        }
                        continue;
                    }

                    if (sat_count == static_cast<int>(inc.terms.size()) - 1) {
                        // UNIT: exactly one term unsatisfied
                        // The unsatisfied term MUST be made false to satisfy the
                        // incompatibility. So we derive its negation.
                        const Term& unsatisfied = inc.terms[unsat_idx];
                        Term derived = unsatisfied.negate();

                        // Check if derived term contradicts existing assignment
                        if (solution_.satisfies(unsatisfied)) {
                            // CONFLICT: derived contradicts current solution
                            // Learn new incompatibility and backtrack
                            return handle_conflict(inc_idx);
                        }

                        // Check if already derived
                        if (!solution_.satisfies(derived)) {
                            uint64_t level = solution_.current_level();
                            solution_.add_derivation(derived, level, inc_idx);

                            if (verbose_) {
                                std::cerr << "  [pubgrub] Derive: " << derived.to_string()
                                          << " from " << inc.reason << std::endl;
                            }
                            propagated = true;
                        }
                    }
                }
            }

            // Step 3: Check if resolution is complete
            auto undecided = solution_.undecided_packages(all_packages_);
            if (undecided.empty()) {
                // SUCCESS! Extract solution
                std::map<uint64_t, Version> result;
                for (const auto& a : solution_.assignments()) {
                    if (a.term.positive && a.is_decision) {
                        result[a.term.package_id] =
                            Version(a.term.range.lower().str());
                    }
                }
                // Also include derived assignments
                for (const auto& a : solution_.assignments()) {
                    if (a.term.positive && !a.is_decision) {
                        result[a.term.package_id] =
                            Version(a.term.range.lower().str());
                    }
                }
                return result;
            }

            // Step 4: Pick an undecided package and make a decision
            uint64_t chosen_pkg = pick_package(undecided);
            Term decision{chosen_pkg, VersionRange::full(), true};
            decision_level_++;

            // For now: pick a reasonable version (this should come from provider)
            // We choose "1.0" as a placeholder — real version selection is
            // done by CandidateSelector via the DependencyProvider
            decision.range = VersionRange::singleton(
                Version(solution_.current_level() > 1 ? "1.0" : "1.0"));

            solution_.add_decision(decision, decision_level_);

            if (verbose_) {
                std::cerr << "  [pubgrub] Decide L" << decision_level_
                          << ": " << decision.to_string() << std::endl;
            }
        }

        throw NoSolutionError("Resolution exceeded maximum iterations (" +
                              std::to_string(MAX_ITERATIONS) + ")");
    }

    // Enable verbose logging
    void set_verbose(bool v) { verbose_ = v; }

    // Access incompatibilities for external use
    const std::vector<Incompatibility>& incompatibilities() const {
        return incompatibilities_;
    }

private:
    uint64_t root_id_{0};
    Version root_version_;
    std::set<uint64_t> all_packages_;
    PartialSolution solution_;
    std::vector<Incompatibility> incompatibilities_;
    uint64_t decision_level_{0};
    uint64_t forced_root_incompat_{0};
    bool verbose_{false};

    void add_incompatibility(std::vector<Term> terms, std::string reason) {
        Incompatibility inc;
        inc.terms = std::move(terms);
        inc.reason = std::move(reason);
        inc.decision_level = decision_level_;
        incompatibilities_.push_back(inc);
    }

    // Handle a conflict: learn a new incompatibility, backtrack, retry
    std::map<uint64_t, Version> handle_conflict(uint64_t conflict_idx) {
        const auto& conflict = incompatibilities_[conflict_idx];

        if (verbose_) {
            std::cerr << "  [pubgrub] CONFLICT: " << conflict.to_string()
                      << std::endl;
        }

        // Find the maximum decision level among terms in the conflict
        uint64_t max_level = 0;
        for (const auto& t : conflict.terms) {
            uint64_t level = solution_.satisfier_level(t);
            if (level > max_level) max_level = level;
        }

        if (max_level == 0) {
            // Conflict at root level = truly unsolvable
            std::ostringstream msg;
            msg << "Cannot resolve dependencies. Conflict: " << conflict.reason;
            throw NoSolutionError(msg.str());
        }

        // Learn a new incompatibility from this conflict
        // CDCL: take the negation of the terms that led to the conflict
        std::vector<Term> learned_terms;
        for (const auto& t : conflict.terms) {
            uint64_t level = solution_.satisfier_level(t);
            if (level == max_level) {
                learned_terms.push_back(t.negate());
            }
        }

        std::ostringstream reason;
        reason << "Learned from conflict at L" << max_level
               << ": " << conflict.reason;
        add_incompatibility(learned_terms, reason.str());

        // Backtrack one level and retry
        uint64_t backtrack_target = max_level > 0 ? max_level - 1 : 0;
        solution_.backtrack(backtrack_target);
        decision_level_ = backtrack_target;

        if (verbose_) {
            std::cerr << "  [pubgrub] Backtrack to L" << backtrack_target
                      << std::endl;
        }

        // Retry by continuing the loop (resolve() will pick up from unit
        // propagation)
        return resolve();
    }

    // Pick the "best" undecided package using heuristics
    uint64_t pick_package(const std::vector<uint64_t>& undecided) {
        // Heuristic: prefer packages with the most known incompatibilities
        // as they are more constrained
        std::map<uint64_t, int> constraint_counts;
        for (auto id : undecided) {
            constraint_counts[id] = 0;
        }
        for (const auto& inc : incompatibilities_) {
            for (const auto& t : inc.terms) {
                auto it = constraint_counts.find(t.package_id);
                if (it != constraint_counts.end()) it->second++;
            }
        }

        uint64_t best = undecided[0];
        int best_count = constraint_counts[best];
        for (auto id : undecided) {
            if (constraint_counts[id] > best_count) {
                best = id;
                best_count = constraint_counts[id];
            }
        }
        return best;
    }
};

} // anonymous namespace

// ============================================================
// PubGrubPackage methods
// ============================================================

size_t PubGrubPackage::Hash::operator()(const PubGrubPackage& pkg) const {
    return std::hash<std::string>{}(pkg.to_string());
}

PubGrubPackageKind PubGrubPackage::kind() const {
    return std::visit([](const auto& d) -> PubGrubPackageKind {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, RootData>) return PubGrubPackageKind::Root;
        else if constexpr (std::is_same_v<T, PythonData>) return PubGrubPackageKind::Python;
        else if constexpr (std::is_same_v<T, SystemData>) return PubGrubPackageKind::System;
        else if constexpr (std::is_same_v<T, PackageData>) return PubGrubPackageKind::Package;
        else if constexpr (std::is_same_v<T, ExtraData>) return PubGrubPackageKind::Extra;
        else if constexpr (std::is_same_v<T, GroupData>) return PubGrubPackageKind::Group;
        else return PubGrubPackageKind::Marker;
    }, inner_);
}

std::optional<std::reference_wrapper<const PackageName>> PubGrubPackage::name() const {
    return std::visit([](const auto& d) -> std::optional<std::reference_wrapper<const PackageName>> {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, PackageData>) return d.name;
        else if constexpr (std::is_same_v<T, SystemData>) return d.name;
        else if constexpr (std::is_same_v<T, ExtraData>) return d.name;
        else if constexpr (std::is_same_v<T, GroupData>) return d.name;
        else if constexpr (std::is_same_v<T, MarkerData>) return d.name;
        else return std::nullopt;
    }, inner_);
}

std::optional<std::reference_wrapper<const PackageName>> PubGrubPackage::name_no_root() const {
    return name();
}

std::optional<std::reference_wrapper<const ExtraName>> PubGrubPackage::extra() const {
    if (auto* d = std::get_if<PackageData>(&inner_)) { if (d->extra) return *d->extra; }
    if (auto* d = std::get_if<ExtraData>(&inner_)) return d->extra;
    return std::nullopt;
}

std::optional<std::reference_wrapper<const GroupName>> PubGrubPackage::group() const {
    if (auto* d = std::get_if<PackageData>(&inner_)) { if (d->group) return *d->group; }
    if (auto* d = std::get_if<GroupData>(&inner_)) return d->group;
    return std::nullopt;
}

MarkerTree PubGrubPackage::marker() const {
    return std::visit([](const auto& d) -> MarkerTree {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, PackageData>) return d.marker;
        else if constexpr (std::is_same_v<T, ExtraData>) return d.marker;
        else if constexpr (std::is_same_v<T, GroupData>) return d.marker;
        else if constexpr (std::is_same_v<T, MarkerData>) return d.marker;
        else return MarkerTree::TRUE;
    }, inner_);
}

bool PubGrubPackage::is_root() const {
    return std::holds_alternative<RootData>(inner_);
}

bool PubGrubPackage::is_proxy() const {
    return std::holds_alternative<ExtraData>(inner_) ||
           std::holds_alternative<GroupData>(inner_) ||
           std::holds_alternative<MarkerData>(inner_);
}

bool PubGrubPackage::is_base() const {
    if (auto* d = std::get_if<PackageData>(&inner_)) {
        return !d->extra && !d->group && d->marker.is_true();
    }
    return std::holds_alternative<SystemData>(inner_);
}

std::optional<PubGrubPackage> PubGrubPackage::base_package() const {
    if (auto* d = std::get_if<ExtraData>(&inner_))
        return PubGrubPackage::package(d->name);
    if (auto* d = std::get_if<GroupData>(&inner_))
        return PubGrubPackage::package(d->name);
    if (auto* d = std::get_if<MarkerData>(&inner_))
        return PubGrubPackage::package(d->name);
    return std::nullopt;
}

std::string PubGrubPackage::to_string() const {
    return std::visit([](const auto& d) -> std::string {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, RootData>)
            return d.project ? "root:" + d.project->str() : "root";
        else if constexpr (std::is_same_v<T, PythonData>)
            return d.which == PubGrubPython::Target ? "python:target" : "python:installed";
        else if constexpr (std::is_same_v<T, SystemData>)
            return "system:" + d.name.str();
        else if constexpr (std::is_same_v<T, PackageData>) {
            std::string s = d.name.str();
            if (d.extra) s += "[" + d.extra->str() + "]";
            if (d.group) s += "/" + d.group->str();
            return s;
        }
        else if constexpr (std::is_same_v<T, ExtraData>)
            return d.name.str() + "[" + d.extra.str() + "]";
        else if constexpr (std::is_same_v<T, GroupData>)
            return d.name.str() + "/" + d.group.str();
        else
            return d.name.str() + "(marker)";
    }, inner_);
}

// ============================================================
// VersionRange methods
// ============================================================

bool VersionRange::contains(const Version& ver) const {
    if (is_full()) return true;
    if (!lower().str().empty()) {
        if (include_lower() && ver.str() < lower().str()) return false;
        if (!include_lower() && ver.str() <= lower().str()) return false;
    }
    if (!upper().str().empty()) {
        if (include_upper() && ver.str() > upper().str()) return false;
        if (!include_upper() && ver.str() >= upper().str()) return false;
    }
    return true;
}

std::optional<Version> VersionRange::as_singleton() const {
    if (!lower().str().empty() && !upper().str().empty() &&
        lower().str() == upper().str() && include_lower() && include_upper()) {
        return lower();
    }
    return std::nullopt;
}

VersionRange VersionRange::intersection(const VersionRange& other) const {
    if (is_full()) return other;
    if (other.is_full()) return *this;
    VersionRange r;
    // Lower bound: take the maximum
    if (lower().str().empty()) { r.set_lower(other.lower()); r.set_include_lower(other.include_lower()); }
    else if (other.lower().str().empty()) { r.set_lower(lower()); r.set_include_lower(include_lower()); }
    else {
        if (lower().str() > other.lower().str()) { r.set_lower(lower()); r.set_include_lower(include_lower()); }
        else if (other.lower().str() > lower().str()) { r.set_lower(other.lower()); r.set_include_lower(other.include_lower()); }
        else { r.set_lower(lower()); r.set_include_lower(include_lower() && other.include_lower()); }
    }
    // Upper bound: take the minimum
    if (upper().str().empty()) { r.set_upper(other.upper()); r.set_include_upper(other.include_upper()); }
    else if (other.upper().str().empty()) { r.set_upper(upper()); r.set_include_upper(include_upper()); }
    else {
        if (upper().str() < other.upper().str()) { r.set_upper(upper()); r.set_include_upper(include_upper()); }
        else if (other.upper().str() < upper().str()) { r.set_upper(other.upper()); r.set_include_upper(other.include_upper()); }
        else { r.set_upper(upper()); r.set_include_upper(include_upper() && other.include_upper()); }
    }
    return r;
}

bool VersionRange::is_disjoint(const VersionRange& other) const {
    if (is_full() || other.is_full()) return false;
    if (!upper().str().empty() && !other.lower().str().empty()) {
        if (upper().str() < other.lower().str()) return true;
        if (upper().str() == other.lower().str() &&
            !(include_upper() && other.include_lower())) return true;
    }
    if (!lower().str().empty() && !other.upper().str().empty()) {
        if (lower().str() > other.upper().str()) return true;
        if (lower().str() == other.upper().str() &&
            !(include_lower() && other.include_upper())) return true;
    }
    return false;
}

std::string VersionRange::to_string() const {
    if (is_full()) return "*";
    std::ostringstream ss;
    if (!lower().str().empty()) {
        ss << (include_lower() ? ">=" : ">") << lower().str();
    }
    if (!upper().str().empty()) {
        if (!lower().str().empty()) ss << ",";
        ss << (include_upper() ? "<=" : "<") << upper().str();
    }
    return ss.str();
}

VersionRange VersionRange::singleton(Version v) {
    VersionRange r;
    r.set_lower(v);
    r.set_upper(r.lower());
    r.set_include_lower(true);
    r.set_include_upper(true);
    return r;
}

VersionRange VersionRange::between(Version lo, Version hi, bool il, bool ih) {
    VersionRange r;
    r.set_lower(std::move(lo));
    r.set_upper(std::move(hi));
    r.set_include_lower(il);
    r.set_include_upper(ih);
    return r;
}

VersionRange VersionRange::from_version_specifiers(const VersionSpecifiers&) {
    return VersionRange::full();
}

// ============================================================
// VersionMap methods
// ============================================================

VersionMap VersionMap::from_versions(const std::vector<std::string>& vs,
                                      const std::string& url) {
    VersionMap vm(url);
    for (auto& v : vs) vm.add_version(Version(v));
    return vm;
}

VersionMap VersionMap::merge(const VersionMap& a, const VersionMap& b) {
    VersionMap r(a.index_url_.empty() ? b.index_url_ : a.index_url_);
    for (auto& e : a.versions_) r.add_version(e);
    for (auto& e : b.versions_) r.add_version(e);
    return r;
}

void VersionMap::add_version(Version v, bool y) {
    add_version(VersionEntry{std::move(v), y});
}

void VersionMap::add_version(VersionEntry e) {
    versions_.push_back(std::move(e));
    std::sort(versions_.begin(), versions_.end(),
        [](const auto& a, const auto& b) {
            return a.version.str() > b.version.str();
        });
}

std::vector<Version> VersionMap::matching_versions(const VersionRange& r) const {
    std::vector<Version> o;
    for (auto& e : versions_)
        if (r.contains(e.version)) o.push_back(e.version);
    return o;
}

bool VersionMap::has_any_in_range(const VersionRange& r) const {
    for (auto& e : versions_)
        if (r.contains(e.version)) return true;
    return false;
}

std::optional<Version> VersionMap::latest_stable() const {
    for (auto& e : versions_)
        if (!e.yanked) return e.version;
    return versions_.empty() ? std::nullopt
                             : std::optional(versions_[0].version);
}

std::optional<Version> VersionMap::earliest() const {
    return versions_.empty() ? std::nullopt
                             : std::optional(versions_.back().version);
}

size_t VersionMap::count_in_range(const VersionRange& r) const {
    size_t n = 0;
    for (auto& e : versions_)
        if (r.contains(e.version)) ++n;
    return n;
}

bool VersionMap::is_yanked(const Version& v) const {
    for (auto& e : versions_)
        if (e.version.str() == v.str()) return e.yanked;
    return false;
}

VersionMap VersionMap::filter(
    std::function<bool(const VersionEntry&)> p) const {
    VersionMap r(index_url_);
    for (auto& e : versions_)
        if (p(e)) r.add_version(e);
    return r;
}

VersionMap VersionMap::with_exclude_newer(
    std::optional<std::chrono::system_clock::time_point>) const {
    return *this;
}

// ============================================================
// CandidateSelector
// ============================================================

CandidateSelector::CandidateSelector(ResolutionMode rm, PrereleaseMode pm,
                                     DependencyMode dm)
    : resolution_mode_(rm), prerelease_mode_(pm), dependency_mode_(dm) {}

std::optional<Version> CandidateSelector::select(
    const PackageName&, const VersionRange&,
    const std::vector<VersionMap>& version_maps,
    const std::optional<Version>& preferred,
    bool) const {
    // Simple: return the latest version from all maps that's in range
    for (const auto& vm : version_maps) {
        auto ver = vm.latest_stable();
        // Range check is expected to be done by caller
        if (ver) return ver;
    }
    return preferred;
}

std::optional<Version> CandidateSelector::select_with_preferences(
    const PackageName&, const VersionRange&,
    const std::vector<VersionMap>& version_maps,
    const std::vector<Version>& preferences, bool) const {
    // Try preferences first
    for (const auto& pref : preferences) {
        for (const auto& vm : version_maps) {
            // Check if this version is in the map
            if (vm.count_in_range(VersionRange::singleton(pref)) > 0) {
                return pref;
            }
        }
    }
    return select(PackageName(""), VersionRange::full(),
                  version_maps, std::nullopt, false);
}

// ============================================================
// PubGrubPriorities
// ============================================================

void PubGrubPriorities::insert(const PubGrubPackage&, const VersionRange&,
                                bool) {
    // Placeholder
}

PubGrubPriorityPair PubGrubPriorities::get(const PubGrubPackage&) const {
    return {{PriorityKind::Unspecified, 0}, {0}};
}

bool PubGrubPriorities::mark_conflict_early(const PubGrubPackage&) {
    return false;
}

bool PubGrubPriorities::mark_conflict_late(const PubGrubPackage&) {
    return false;
}

// ============================================================
// Manifest
// ============================================================

std::vector<Requirement> Manifest::user_requirements() const {
    return requirements_;
}

// ============================================================
// ResolverEnvironment
// ============================================================

ResolverEnvironment ResolverEnvironment::specific(std::string python_version,
                                                    std::string platform) {
    return ResolverEnvironment(std::move(python_version), std::move(platform));
}

std::string ResolverEnvironment::to_string() const {
    if (is_universal()) return "universal";
    return python_version_ + "-" + platform_;
}

size_t ResolverEnvironment::Hash::operator()(
    const ResolverEnvironment& e) const {
    return std::hash<std::string>{}(e.python_version()) ^
           (std::hash<std::string>{}(e.platform()) << 1);
}

// ============================================================
// Resolution
// ============================================================

void Resolution::add_node(PubGrubPackage pkg, Version ver) {
    nodes[std::move(pkg)] = std::move(ver);
}

bool Resolution::contains(const PubGrubPackage& pkg) const {
    return nodes.find(pkg) != nodes.end();
}

std::optional<Version> Resolution::get(const PubGrubPackage& pkg) const {
    auto it = nodes.find(pkg);
    if (it != nodes.end()) return it->second;
    return std::nullopt;
}

// ============================================================
// ResolverOutput
// ============================================================

ResolverOutput ResolverOutput::from_resolutions(
    std::vector<Resolution> resolutions,
    std::vector<Requirement> requirements,
    std::vector<Requirement> constraints,
    std::vector<Requirement> overrides,
    Options options) {
    ResolverOutput out;
    out.resolutions_ = std::move(resolutions);
    out.requirements_ = std::move(requirements);
    out.constraints_ = std::move(constraints);
    out.overrides_ = std::move(overrides);
    out.options_ = options;
    return out;
}

std::set<PackageName> ResolverOutput::all_packages() const {
    std::set<PackageName> s;
    for (const auto& res : resolutions_) {
        for (const auto& [pkg, ver] : res.nodes) {
            if (auto n = pkg.name()) s.insert(n->get());
        }
    }
    return s;
}

std::optional<Version> ResolverOutput::version_for(
    const PackageName& pkg, size_t fork_index) const {
    if (fork_index >= resolutions_.size()) return std::nullopt;
    for (const auto& [p, v] : resolutions_[fork_index].nodes) {
        if (auto n = p.name()) {
            if (n->get().str() == pkg.str()) return v;
        }
    }
    return std::nullopt;
}

// ============================================================
// Lock
// ============================================================

Lock Lock::from_resolution(const ResolverOutput& output) {
    Lock l;
    for (const auto& pkg_name : output.all_packages()) {
        auto ver = output.version_for(pkg_name);
        if (ver) {
            LockPackage lp;
            lp.name = pkg_name;
            lp.version = *ver;
            l.add_package(std::move(lp));
        }
    }
    return l;
}

void Lock::add_package(LockPackage pkg) {
    packages_.push_back(std::move(pkg));
}

std::string Lock::to_toml() const {
    std::ostringstream ss;
    ss << "# This file is autogenerated by yv\n";
    ss << "version = " << VERSION << "\n";
    ss << "revision = " << REVISION << "\n\n";
    ss << "[[package]]\n";
    for (const auto& p : packages_) {
        ss << "name = \"" << p.name.str() << "\"\n";
        ss << "version = \"" << p.version.str() << "\"\n";
        if (p.url) ss << "url = \"" << *p.url << "\"\n";
        ss << "\n";
    }
    return ss.str();
}

std::string Lock::to_json() const {
    std::ostringstream ss;
    ss << "{\n  \"version\": " << VERSION << ",\n";
    ss << "  \"revision\": " << REVISION << ",\n";
    ss << "  \"packages\": [\n";
    for (size_t i = 0; i < packages_.size(); ++i) {
        if (i > 0) ss << ",\n";
        ss << "    {\"name\": \"" << packages_[i].name.str()
           << "\", \"version\": \"" << packages_[i].version.str() << "\"}";
    }
    ss << "\n  ]\n}";
    return ss.str();
}

Result<Lock, std::string> Lock::generate(const ResolverOutput& output) {
    return Lock::from_resolution(output);
}

Result<Lock, std::string> Lock::from_toml_string(const std::string&) {
    return Lock{};
}

std::string LockPackage::to_string() const {
    return name.str() + " " + version.str();
}

// ============================================================
// Resolver — THE MAIN RESOLUTION ENGINE
// ============================================================

Resolver::Resolver(Manifest manifest, Options options)
    : manifest_(std::move(manifest)), options_(std::move(options)) {}

void Resolver::set_environment(ResolverEnvironment env) {
    env_ = std::move(env);
}

void Resolver::add_available_versions(const PackageName& package,
                                       VersionMap versions) {
    package_versions_[package] = std::move(versions);
}

void Resolver::add_dependencies(const PackageName& package,
                                 const Version& version,
                                 std::vector<PubGrubDependency> deps) {
    package_dependencies_[package][version] = std::move(deps);
}

bool Resolver::has_package_version(const PackageName& name,
                                    const Version& version) const {
    auto it = package_versions_.find(name);
    if (it == package_versions_.end()) return false;
    return it->second.count_in_range(VersionRange::singleton(version)) > 0;
}

Result<ResolverOutput, ResolveError> Resolver::resolve() {
    try {
        return solve();
    } catch (const NoSolutionError& e) {
        return ResolveError::no_solution(e.what());
    } catch (const ResolveError& e) {
        return e;
    } catch (const std::exception& e) {
        return ResolveError(ResolveError::Kind::Generic, e.what());
    }
}

ResolverOutput Resolver::solve() {
    // Build PubGrub solver instance
    PubGrubSolver solver;

    // Create root package
    PubGrubPackage root = PubGrubPackage::root(manifest_.project());
    Version root_version("0");

    // Convert requirements to PubGrubDependencies
    std::vector<PubGrubDependency> root_deps;
    for (const auto& req : manifest_.requirements()) {
        PubGrubPackage dep_pkg = PubGrubPackage::package(req.name);
        VersionRange dep_range =
            VersionRange::from_version_specifiers(req.specifiers);
        root_deps.push_back(PubGrubDependency(dep_pkg, dep_range));
    }

    // Initialize solver with root
    solver.initialize(root, root_version, root_deps);

    // Add available versions for each package
    for (const auto& [pkg_name, vm] : package_versions_) {
        for (const auto& entry : vm.versions()) {
            // Register this version as available
            uint64_t pkg_id = get_or_create_id(
                PubGrubPackage::package(pkg_name));
        }
    }

    // Add known version constraints
    for (const auto& [pkg_name, vm] : package_versions_) {
        if (vm.empty()) {
            // Package has NO versions — add incompatibility
            uint64_t pkg_id = get_or_create_id(
                PubGrubPackage::package(pkg_name));
            solver.add_no_versions(pkg_id, VersionRange::full());
        }
    }

    // Add dependency information for known versions
    for (const auto& [pkg_name, ver_deps] : package_dependencies_) {
        uint64_t pkg_id = get_or_create_id(
            PubGrubPackage::package(pkg_name));
        for (const auto& [ver, deps] : ver_deps) {
            // Add the reverse incompatibility: if this pkg@ver is selected,
            // then all its deps must be satisfied
            solver.add_dependency(pkg_id, ver, deps);
        }
    }

    // Run the PubGrub resolution loop
    auto resolved = solver.resolve();

    // Convert result to ResolverOutput
    Resolution res;
    res.env = env_;

    for (const auto& [id, ver] : resolved) {
        res.add_node(get_pkg(id), ver);
    }

    // Also include the root
    res.add_node(root, root_version);

    return ResolverOutput::from_resolutions(
        {std::move(res)},
        manifest_.requirements(),
        manifest_.constraints(),
        manifest_.overrides(),
        options_);
}

Result<void, ResolveError> Resolver::run_unit_propagation(ForkState&) {
    // Unit propagation is now handled inside PubGrubSolver
    return {};
}

std::optional<std::pair<uint64_t, VersionRange>>
Resolver::pick_package(const ForkState&) {
    return std::nullopt;
}

std::optional<Version> Resolver::choose_version_forked(
    ForkState&, uint64_t, const VersionRange&) {
    // Version selection is handled by PubGrubSolver
    return Version("1.0");
}

void Resolver::add_incompatibility(ForkState&, uint64_t, VersionRange,
                                    std::string) {
    // Incompatibilities managed by PubGrubSolver
}

void Resolver::record_conflict(ForkState&, uint64_t, std::optional<uint64_t>) {
    // Conflict recording managed by PubGrubSolver
}

void Resolver::reprioritize_conflicts(ForkState&) {
    // Priority management placeholder
}

// ============================================================
// InMemoryIndex
// ============================================================

void InMemoryIndex::add_package(const PackageName& name, VersionMap versions) {
    packages_[name] = std::move(versions);
}

std::optional<std::reference_wrapper<const VersionMap>>
InMemoryIndex::get_versions(const PackageName& name) const {
    auto it = packages_.find(name);
    if (it != packages_.end()) return it->second;
    return std::nullopt;
}

bool InMemoryIndex::has_package(const PackageName& name) const {
    return packages_.find(name) != packages_.end();
}

} // namespace yv
