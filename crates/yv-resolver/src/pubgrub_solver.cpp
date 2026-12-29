#include "yv/resolver/pubgrub_solver.hpp"

#include <algorithm>
#include <deque>
#include <limits>
#include <sstream>

namespace yv::resolver {

// ============================================================
// PubGrubSolver (CDCL)
// ============================================================

PubGrubSolver::PubGrubSolver(const DependencyProvider& provider, std::size_t max_iterations)
    : provider_(provider), max_iterations_(max_iterations) {}

std::size_t PubGrubSolver::add_incompatibility(Incompatibility inc,
                                               std::shared_ptr<DerivationTree> deriv) {
    // Предотвращаем добавление дублирующих несовместимостей
    for (std::size_t i = 0; i < store_.size(); ++i) {
        if (store_[i].incompat.terms == inc.terms && store_[i].incompat.kind == inc.kind) {
            return i;
        }
    }
    std::size_t idx = store_.size();
    for (const auto& [pkg, _] : inc.terms) {
        by_package_[pkg].push_back(idx);
    }
    store_.push_back(StoredIncompatibility{std::move(inc), std::move(deriv)});
    return idx;
}

Term PubGrubSolver::current_term(const PubGrubPackage& pkg) const {
    Term acc = Term::any();
    for (const auto& a : assignments_) {
        if (a.package == pkg) {
            acc = acc.intersection(a.term);
        }
    }
    return acc;
}

std::optional<yv::Version> PubGrubSolver::decided_version(const PubGrubPackage& pkg) const {
    for (auto it = assignments_.rbegin(); it != assignments_.rend(); ++it) {
        if (it->package == pkg && it->kind == Assignment::Kind::Decision && it->version) {
            return it->version;
        }
    }
    return std::nullopt;
}

PubGrubSolver::IncompatRelation PubGrubSolver::evaluate_incompatibility(
    const Incompatibility& inc, PubGrubPackage& almost_pkg) const {
    std::size_t unsatisfied_count = 0;
    PubGrubPackage last_unsat;

    for (const auto& [pkg, term] : inc.terms) {
        Term cur = current_term(pkg);
        SetRelation rel = cur.relation(term);
        if (rel == SetRelation::Contradicted) {
            return IncompatRelation::Contradicted;
        }
        if (rel == SetRelation::Inconclusive) {
            ++unsatisfied_count;
            if (unsatisfied_count > 1) return IncompatRelation::Inconclusive;
            last_unsat = pkg;
        }
    }

    if (unsatisfied_count == 0) return IncompatRelation::Satisfied;
    almost_pkg = std::move(last_unsat);
    return IncompatRelation::AlmostSatisfied;
}

std::optional<std::size_t> PubGrubSolver::unit_propagation(const PubGrubPackage& initial_pkg) {
    std::deque<PubGrubPackage> changed;
    changed.push_back(initial_pkg);

    while (!changed.empty()) {
        PubGrubPackage pkg = std::move(changed.front());
        changed.pop_front();

        auto it = by_package_.find(pkg);
        if (it == by_package_.end()) continue;

        // Копируем индексы, чтобы безопасно итерироваться
        auto indices = it->second;
        for (auto rit = indices.rbegin(); rit != indices.rend(); ++rit) {
            const std::size_t idx = *rit;
            PubGrubPackage almost_pkg;
            auto rel = evaluate_incompatibility(store_[idx].incompat, almost_pkg);
            if (rel == IncompatRelation::Satisfied) {
                return idx;
            }
            if (rel == IncompatRelation::AlmostSatisfied) {
                const Term& inc_term = store_[idx].incompat.terms.at(almost_pkg);
                Term derived_term = inc_term.negate();
                Term before = current_term(almost_pkg);
                Term after = before.intersection(derived_term);
                if (after.is_empty()) {
                    return idx;
                }
                if (after.as_ranges() != before.as_ranges()) {
                    Assignment a;
                    a.kind = Assignment::Kind::Derivation;
                    a.package = almost_pkg;
                    a.term = derived_term;
                    a.decision_level = current_level_;
                    a.cause_index = idx;
                    assignments_.push_back(std::move(a));
                    changed.push_back(almost_pkg);
                }
            }
        }
    }
    return std::nullopt;
}

void PubGrubSolver::backtrack(std::size_t target_level) {
    std::erase_if(assignments_, [&](const Assignment& a) {
        return a.decision_level > target_level;
    });
    current_level_ = target_level;
}

std::size_t PubGrubSolver::resolve_conflict(std::size_t conflict_idx) {
    Incompatibility cur = store_[conflict_idx].incompat;
    std::shared_ptr<DerivationTree> cur_deriv = store_[conflict_idx].derivation;

    while (true) {
        // Если конфликт касается только корня (или пуст) — решение невозможно
        if (cur.terms.empty() ||
            (cur.terms.size() == 1 && cur.terms.begin()->first.is_root())) {
            std::string msg = DefaultStringReporter::report(*cur_deriv);
            throw PubGrubError(msg, cur_deriv);
        }

        // Найти наиболее поздний satisfier в стеке assignments_ для любого терма в cur
        std::optional<std::size_t> satisfier_pos;
        PubGrubPackage satisfier_pkg;
        std::size_t satisfier_level = 0;
        std::size_t previous_level = 0;

        for (const auto& [pkg, term] : cur.terms) {
            Term acc = Term::any();
            std::optional<std::size_t> pkg_sat_pos;
            std::size_t pkg_sat_level = 0;
            for (std::size_t i = 0; i < assignments_.size(); ++i) {
                if (assignments_[i].package != pkg) continue;
                acc = acc.intersection(assignments_[i].term);
                if (acc.relation(term) == SetRelation::Satisfied) {
                    pkg_sat_pos = i;
                    pkg_sat_level = assignments_[i].decision_level;
                    break;
                }
            }
            if (!pkg_sat_pos) continue;
            if (!satisfier_pos || *pkg_sat_pos > *satisfier_pos) {
                if (satisfier_pos) previous_level = std::max(previous_level, satisfier_level);
                satisfier_pos = *pkg_sat_pos;
                satisfier_pkg = pkg;
                satisfier_level = pkg_sat_level;
            } else {
                previous_level = std::max(previous_level, pkg_sat_level);
            }
        }

        if (!satisfier_pos) {
            std::string msg = DefaultStringReporter::report(*cur_deriv);
            throw PubGrubError(msg, cur_deriv);
        }

        const Assignment& sat = assignments_[*satisfier_pos];

        // Если satisfier — это Decision, либо previous_level < satisfier_level —
        // мы нашли точку отката!
        if (sat.kind == Assignment::Kind::Decision || previous_level < satisfier_level) {
            if (satisfier_level == 0) {
                std::string msg = DefaultStringReporter::report(*cur_deriv);
                throw PubGrubError(msg, cur_deriv);
            }
            backtrack(previous_level);
            return add_incompatibility(std::move(cur), std::move(cur_deriv));
        }

        // Иначе sat — Derivation на том же decision_level: выполняем шаг резолюции с его причиной
        if (!sat.cause_index.has_value()) {
            std::string msg = DefaultStringReporter::report(*cur_deriv);
            throw PubGrubError(msg, cur_deriv);
        }
        const StoredIncompatibility& cause = store_[*sat.cause_index];

        Incompatibility resolved;
        resolved.kind = IncompatibilityKind::Custom;
        resolved.detail = "derived conflict";

        // Объединяем термы из cur и cause, исключая satisfier_pkg
        for (const auto& [p, t] : cur.terms) {
            if (p == satisfier_pkg) continue;
            resolved.terms[p] = t;
        }
        for (const auto& [p, t] : cause.incompat.terms) {
            if (p == satisfier_pkg) continue;
            auto it = resolved.terms.find(p);
            if (it == resolved.terms.end()) {
                resolved.terms[p] = t;
            } else {
                it->second = it->second.intersection(t);
            }
        }

        // Проверяем остаточный терм satisfier_pkg (если sat.term не покрывал целиком cur[satisfier_pkg])
        const Term& cur_sat_term = cur.terms.at(satisfier_pkg);
        if (sat.term.relation(cur_sat_term) != SetRelation::Satisfied) {
            Term diff = cur_sat_term.intersection(sat.term.negate());
            if (!diff.is_empty()) {
                resolved.terms[satisfier_pkg] = std::move(diff);
            }
        }

        auto next_deriv = DerivationTree::derived(cur_deriv, cause.derivation, resolved.terms);
        cur = std::move(resolved);
        cur_deriv = std::move(next_deriv);
    }
}

std::optional<PubGrubPackage> PubGrubSolver::choose_next_package() const {
    std::set<PubGrubPackage> candidates;
    for (const auto& a : assignments_) {
        if (decided_version(a.package).has_value()) continue;
        Term t = current_term(a.package);
        if (t.is_positive()) {
            candidates.insert(a.package);
        }
    }
    if (candidates.empty()) return std::nullopt;

    PubGrubPackage best;
    PubGrubPriority best_prio = PubGrubPriority::Unspecified;
    std::size_t best_count = std::numeric_limits<std::size_t>::max();
    bool has_best = false;

    for (const auto& pkg : candidates) {
        Term t = current_term(pkg);
        yv::VersionRanges r = t.as_ranges();
        PubGrubPriority prio = provider_.prioritize(pkg, r);
        std::size_t count = 0;
        for (const auto& v : provider_.available_versions(pkg)) {
            if (r.contains(v)) ++count;
        }
        if (!has_best ||
            static_cast<std::uint8_t>(prio) < static_cast<std::uint8_t>(best_prio) ||
            (prio == best_prio && count < best_count)) {
            best = pkg;
            best_prio = prio;
            best_count = count;
            has_best = true;
        }
    }
    return best;
}

PubGrubSolution PubGrubSolver::solve(const PubGrubPackage& root_pkg,
                                     const yv::Version& root_version) {
    assignments_.clear();
    store_.clear();
    by_package_.clear();
    current_level_ = 0;

    // Начальная несовместимость: корень обязан иметь версию root_version
    {
        Incompatibility root_inc;
        root_inc.kind = IncompatibilityKind::NotRoot;
        root_inc.terms[root_pkg] = Term::negative_range(yv::VersionRanges::singleton(root_version));
        root_inc.detail = "root package constraint";
        auto deriv = DerivationTree::external(root_pkg, root_inc.terms[root_pkg], root_inc.to_string());
        add_incompatibility(std::move(root_inc), std::move(deriv));
    }

    PubGrubPackage next_pkg = root_pkg;

    for (std::size_t iter = 0; iter < max_iterations_; ++iter) {
        // 1. Распространение ограничений (Unit Propagation)
        while (auto conflict = unit_propagation(next_pkg)) {
            std::size_t learned_idx = resolve_conflict(*conflict);
            const auto& learned = store_[learned_idx].incompat;
            if (!learned.terms.empty()) {
                next_pkg = learned.terms.begin()->first;
            } else {
                next_pkg = root_pkg;
            }
        }

        // 2. Выбор следующего пакета
        auto chosen_pkg_opt = choose_next_package();
        if (!chosen_pkg_opt) {
            // Все пакеты с положительными термами получили Decision — решение найдено!
            PubGrubSolution sol;
            for (const auto& a : assignments_) {
                if (a.kind == Assignment::Kind::Decision && a.version) {
                    sol[a.package] = *a.version;
                }
            }
            return sol;
        }
        next_pkg = *chosen_pkg_opt;

        // 3. Выбор версии для next_pkg
        Term cur = current_term(next_pkg);
        yv::VersionRanges allowed = cur.as_ranges();
        auto ver_opt = provider_.choose_version(next_pkg, allowed);

        if (!ver_opt) {
            Incompatibility no_ver;
            no_ver.kind = IncompatibilityKind::NoVersions;
            no_ver.terms[next_pkg] = Term::positive_range(allowed);
            no_ver.detail = "no matching versions available";
            auto deriv = DerivationTree::external(next_pkg, no_ver.terms[next_pkg], no_ver.to_string());
            add_incompatibility(std::move(no_ver), std::move(deriv));
            continue;
        }

        const yv::Version chosen_ver = *ver_opt;

        // 4. Запрос зависимостей выбранной версии
        DependencyList dep_list = provider_.get_dependencies(next_pkg, chosen_ver);
        if (dep_list.unavailable_reason) {
            Incompatibility unavail;
            unavail.kind = IncompatibilityKind::Unavailable;
            unavail.terms[next_pkg] = Term::positive_range(yv::VersionRanges::singleton(chosen_ver));
            unavail.detail = *dep_list.unavailable_reason;
            auto deriv = DerivationTree::external(next_pkg, unavail.terms[next_pkg], unavail.to_string());
            add_incompatibility(std::move(unavail), std::move(deriv));
            continue;
        }

        // 5. Превращаем каждую зависимость (next_pkg == chosen_ver => dep in range)
        // в несовместимость { next_pkg in [chosen_ver], dep not in range }
        bool conflict_immediate = false;
        for (const auto& [dep_pkg, dep_range] : dep_list.dependencies) {
            if (dep_pkg == next_pkg) {
                if (!dep_range.contains(chosen_ver)) {
                    Incompatibility self_inc;
                    self_inc.kind = IncompatibilityKind::FromDependencyOf;
                    self_inc.terms[next_pkg] = Term::positive_range(yv::VersionRanges::singleton(chosen_ver));
                    self_inc.detail = "self-dependency conflict";
                    auto deriv = DerivationTree::external(next_pkg, self_inc.terms[next_pkg], self_inc.to_string());
                    add_incompatibility(std::move(self_inc), std::move(deriv));
                    conflict_immediate = true;
                }
                continue;
            }
            Incompatibility dep_inc;
            dep_inc.kind = IncompatibilityKind::FromDependencyOf;
            dep_inc.terms[next_pkg] = Term::positive_range(yv::VersionRanges::singleton(chosen_ver));
            dep_inc.terms[dep_pkg] = Term::negative_range(dep_range);
            dep_inc.detail = next_pkg.to_string() + "==" + chosen_ver.to_string() +
                             " depends on " + dep_pkg.to_string() + " " + dep_range.to_string();
            auto deriv = DerivationTree::external(next_pkg, dep_inc.terms[next_pkg], dep_inc.detail);
            std::size_t idx = add_incompatibility(std::move(dep_inc), std::move(deriv));

            // Если текущие назначения уже противоречат этой зависимости — не делаем Decision
            PubGrubPackage dummy;
            if (evaluate_incompatibility(store_[idx].incompat, dummy) == IncompatRelation::Satisfied) {
                conflict_immediate = true;
            }
        }

        if (conflict_immediate) continue;

        // 6. Фиксируем Decision на новом уровне решений
        ++current_level_;
        Assignment dec;
        dec.kind = Assignment::Kind::Decision;
        dec.package = next_pkg;
        dec.term = Term::positive_range(yv::VersionRanges::singleton(chosen_ver));
        dec.decision_level = current_level_;
        dec.version = chosen_ver;
        assignments_.push_back(std::move(dec));
    }

    auto timeout_deriv = DerivationTree::external(
        root_pkg, Term::any(), "PubGrub solver exceeded maximum iteration limit");
    throw PubGrubError("PubGrub solver exceeded maximum iteration limit", timeout_deriv);
}

// ============================================================
// InMemoryDependencyProvider
// ============================================================

InMemoryDependencyProvider::InMemoryDependencyProvider(ResolverOptions options, Manifest manifest)
    : options_(std::move(options)), manifest_(std::move(manifest)) {}

void InMemoryDependencyProvider::add_package(const PubGrubPackage& pkg, PackageRelease release) {
    auto ver = release.version;
    packages_[pkg].insert_or_assign(std::move(ver), std::move(release));
}

void InMemoryDependencyProvider::set_root_dependencies(
    std::vector<std::pair<PubGrubPackage, yv::VersionRanges>> deps) {
    root_deps_ = std::move(deps);
    for (const auto& [p, _] : root_deps_) {
        if (p.is_package()) direct_packages_.insert(p.name());
    }
}

void InMemoryDependencyProvider::mark_direct(const yv::PackageName& name) {
    direct_packages_.insert(name);
}

PubGrubPriority InMemoryDependencyProvider::prioritize(const PubGrubPackage& pkg,
                                                       const yv::VersionRanges& range) const {
    if (pkg.is_root()) return PubGrubPriority::Root;
    if (range.only_version().has_value()) return PubGrubPriority::Singleton;
    if (pkg.is_package() && direct_packages_.contains(pkg.name())) return PubGrubPriority::Explicit;
    return PubGrubPriority::Unspecified;
}

std::vector<yv::Version> InMemoryDependencyProvider::available_versions(
    const PubGrubPackage& pkg) const {
    if (pkg.is_root()) return {yv::Version::parse("0.0.0")};
    auto it = packages_.find(pkg);
    if (it == packages_.end()) return {};
    std::vector<yv::Version> out;
    out.reserve(it->second.size());
    for (const auto& [v, _] : it->second) out.push_back(v);
    return out;
}

std::optional<yv::Version> InMemoryDependencyProvider::choose_version(
    const PubGrubPackage& pkg, const yv::VersionRanges& range) const {
    if (pkg.is_root()) {
        auto v0 = yv::Version::parse("0.0.0");
        return range.contains(v0) ? std::optional<yv::Version>(v0) : std::nullopt;
    }

    // Проверка exclusion
    if (pkg.is_package() && manifest_.is_excluded(pkg.name())) return std::nullopt;

    auto it = packages_.find(pkg);
    if (it == packages_.end()) return std::nullopt;

    // Применение constraints
    yv::VersionRanges effective = range;
    if (pkg.is_package()) {
        if (auto c = manifest_.find_constraint(pkg.name())) {
            if (c->source.is_registry() && c->version_spec().has_value() && !c->version_spec()->is_empty()) {
                effective = effective.intersection(
                    yv::VersionRanges::from_specifiers(*c->version_spec()));
            }
        }
    }

    // Предпочтение из существующего lock-файла (Preferences)
    std::optional<yv::Version> pinned = effective.only_version();
    if (pkg.is_package()) {
        if (const auto* pref = manifest_.preferences.get(pkg.name()); pref && pref->is_pinned()) {
            if (effective.contains(pref->version) && it->second.contains(pref->version)) {
                const auto& rel = it->second.at(pref->version);
                if (!rel.yanked || (pinned && *pinned == pref->version)) {
                    return pref->version;
                }
            }
        }
    }

    // Собираем подходящие стабильные, пререлизные и yanked кандидаты
    std::vector<yv::Version> stable;
    std::vector<yv::Version> prereleases;
    std::vector<yv::Version> yanked_matches;

    for (const auto& [v, rel] : it->second) {
        if (!effective.contains(v)) continue;
        if (!rel.requires_python.is_empty() && !options_.python_requirement.range().is_empty()) {
            if (rel.requires_python.range().intersection(options_.python_requirement.range()).is_empty()) {
                continue;
            }
        }
        if (options_.exclude_newer && rel.upload_time && pkg.is_package()) {
            if (options_.exclude_newer->is_excluded(pkg.name(), rel.upload_time)) continue;
        }
        if (rel.yanked) {
            // Yanked допускается только если запрошена точная версия pin
            if (pinned && *pinned == v) yanked_matches.push_back(v);
            continue;
        }
        if (v.any_prerelease()) prereleases.push_back(v);
        else stable.push_back(v);
    }

    auto pick = [&](const std::vector<yv::Version>& vec) -> std::optional<yv::Version> {
        if (vec.empty()) return std::nullopt;
        bool use_lowest = (options_.resolution_mode == ResolutionMode::Lowest) ||
                          (options_.resolution_mode == ResolutionMode::LowestDirect &&
                           pkg.is_package() && direct_packages_.contains(pkg.name()));
        return use_lowest ? vec.front() : vec.back();
    };

    const auto pre_mode = options_.effective_prerelease_mode();
    if (pre_mode == PrereleaseMode::Allow) {
        std::vector<yv::Version> merged = stable;
        merged.insert(merged.end(), prereleases.begin(), prereleases.end());
        std::sort(merged.begin(), merged.end());
        if (auto v = pick(merged)) return v;
    } else if (pre_mode == PrereleaseMode::Disallow) {
        if (auto v = pick(stable)) return v;
    } else {
        // IfNecessary / Explicit / IfNecessaryOrExplicit: сначала стабильные, затем пререлизы при необходимости
        if (auto v = pick(stable)) return v;
        if (auto v = pick(prereleases)) return v;
    }

    if (auto v = pick(yanked_matches)) return v;
    return std::nullopt;
}

DependencyList InMemoryDependencyProvider::get_dependencies(const PubGrubPackage& pkg,
                                                            const yv::Version& version) const {
    DependencyList out;
    if (pkg.is_root()) {
        for (const auto& [dp, dr] : root_deps_) {
            if (dp.is_package() && manifest_.is_excluded(dp.name())) continue;
            // Применение overrides
            yv::VersionRanges r = dr;
            if (dp.is_package()) {
                if (auto ov = manifest_.find_override(dp.name())) {
                    if (ov->source.is_registry() && ov->version_spec().has_value()) {
                        r = yv::VersionRanges::from_specifiers(*ov->version_spec());
                    }
                }
            }
            out.dependencies.emplace_back(dp, std::move(r));
        }
        return out;
    }

    if (options_.no_deps) return out;

    auto it = packages_.find(pkg);
    if (it == packages_.end()) return out;
    auto vit = it->second.find(version);
    if (vit == it->second.end()) return out;

    for (const auto& [dp, dr] : vit->second.deps) {
        if (dp.is_package() && manifest_.is_excluded(dp.name())) continue;
        yv::VersionRanges r = dr;
        if (dp.is_package()) {
            if (auto ov = manifest_.find_override(dp.name())) {
                if (ov->source.is_registry() && ov->version_spec().has_value()) {
                    r = yv::VersionRanges::from_specifiers(*ov->version_spec());
                }
            }
        }
        out.dependencies.emplace_back(dp, std::move(r));
    }
    return out;
}

} // namespace yv::resolver
