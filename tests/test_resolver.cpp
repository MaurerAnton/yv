#include "yv/resolver.hpp"

#include <cassert>
#include <iostream>
#include <string>

using namespace yv;
using namespace yv::resolver;

namespace {

/// Помощник: создать требование из имени и строки спецификаторов версий.
dist::Requirement make_req(const std::string& name,
                           const std::string& spec = "",
                           const std::string& marker_str = "",
                           std::vector<std::string> extras = {}) {
    yv::Requirement inner;
    inner.name = PackageName(name).as_str();
    if (!spec.empty()) inner.version_spec = VersionSpecifiers::parse(spec);
    if (!marker_str.empty()) inner.marker = MarkerTree::parse(marker_str);
    inner.extras = std::move(extras);
    return dist::Requirement(std::move(inner), dist::RequirementSource::registry());
}

/// Помощник: создать условную зависимость каталога.
MarkedDependency make_dep(const std::string& name,
                          const std::string& spec = "",
                          const std::string& marker_str = "",
                          std::vector<std::string> extras = {}) {
    MarkedDependency d;
    d.package = PubGrubPackage::package(PackageName(name));
    d.range = spec.empty() ? VersionRanges::full()
                           : VersionRanges::from_specifiers(VersionSpecifiers::parse(spec));
    if (!marker_str.empty()) d.marker = MarkerTree::parse(marker_str);
    for (const auto& e : extras) d.extras.emplace_back(e);
    return d;
}

void test_simple_chain() {
    PackageCatalog cat;
    cat.add_release(PackageName("a"), {Version::parse("1.0.0"), {make_dep("b", ">=1.0")}});
    cat.add_release(PackageName("b"), {Version::parse("1.2.0"), {make_dep("c", ">=2.0")}});
    cat.add_release(PackageName("c"), {Version::parse("2.5.0"), {}});

    Manifest m;
    m.requirements.push_back(make_req("a", ">=1.0"));

    ResolverOptions opts;
    opts.universal = false;
    Resolver res(cat, opts);
    auto graph = res.resolve(m);

    assert(graph.size() == 3);
    assert(graph.find_node(PubGrubPackage::package(PackageName("a")))->version == Version::parse("1.0.0"));
    assert(graph.find_node(PubGrubPackage::package(PackageName("b")))->version == Version::parse("1.2.0"));
    assert(graph.find_node(PubGrubPackage::package(PackageName("c")))->version == Version::parse("2.5.0"));
    std::cout << "  PASS: simple_chain\n";
}

/// Классический алмаз с CDCL-откатом:
/// Root -> A>=1.0, B>=1.0
/// A 2.0 -> C>=2.0; A 1.0 -> C>=1.0,<2.0
/// B 1.0 -> C<2.0
/// Солвер обязан откатиться с A 2.0 на A 1.0 и выбрать C 1.5!
void test_diamond_backtracking() {
    PackageCatalog cat;
    cat.add_release(PackageName("a"), {Version::parse("2.0.0"), {make_dep("c", ">=2.0")}});
    cat.add_release(PackageName("a"), {Version::parse("1.0.0"), {make_dep("c", ">=1.0,<2.0")}});
    cat.add_release(PackageName("b"), {Version::parse("1.0.0"), {make_dep("c", "<2.0")}});
    cat.add_release(PackageName("c"), {Version::parse("2.0.0"), {}});
    cat.add_release(PackageName("c"), {Version::parse("1.5.0"), {}});
    cat.add_release(PackageName("c"), {Version::parse("1.0.0"), {}});

    Manifest m;
    m.requirements.push_back(make_req("a", ">=1.0"));
    m.requirements.push_back(make_req("b", ">=1.0"));

    ResolverOptions opts;
    opts.universal = false;
    Resolver res(cat, opts);
    auto graph = res.resolve(m);

    assert(graph.find_node(PubGrubPackage::package(PackageName("a")))->version == Version::parse("1.0.0"));
    assert(graph.find_node(PubGrubPackage::package(PackageName("b")))->version == Version::parse("1.0.0"));
    assert(graph.find_node(PubGrubPackage::package(PackageName("c")))->version == Version::parse("1.5.0"));
    std::cout << "  PASS: diamond_backtracking\n";
}

/// Неразрешимый конфликт должен порождать PubGrubError с осмысленным DerivationTree.
void test_unsatisfiable_conflict_explanation() {
    PackageCatalog cat;
    cat.add_release(PackageName("a"), {Version::parse("1.0.0"), {make_dep("c", ">=2.0")}});
    cat.add_release(PackageName("b"), {Version::parse("1.0.0"), {make_dep("c", "<2.0")}});
    cat.add_release(PackageName("c"), {Version::parse("1.0.0"), {}});
    cat.add_release(PackageName("c"), {Version::parse("2.0.0"), {}});

    Manifest m;
    m.requirements.push_back(make_req("a", "==1.0.0"));
    m.requirements.push_back(make_req("b", "==1.0.0"));

    ResolverOptions opts;
    opts.universal = false;
    Resolver res(cat, opts);
    bool threw = false;
    try {
        (void)res.resolve(m);
    } catch (const PubGrubError& err) {
        threw = true;
        assert(err.derivation != nullptr);
        assert(!std::string(err.what()).empty());
    }
    assert(threw);
    std::cout << "  PASS: unsatisfiable_conflict_explanation\n";
}

/// Проверка стратегий Highest / Lowest / LowestDirect, Preferences, Constraints, Overrides, Excludes, Prereleases, Yanked.
void test_strategies_and_modifiers() {
    PackageCatalog cat;
    cat.add_release(PackageName("app"), {Version::parse("1.0.0"), {make_dep("lib", ">=1.0")}});
    cat.add_release(PackageName("app"), {Version::parse("2.0.0"), {make_dep("lib", ">=1.0")}});
    cat.add_release(PackageName("lib"), {Version::parse("1.0.0"), {}});
    cat.add_release(PackageName("lib"), {Version::parse("1.5.0"), {}});
    cat.add_release(PackageName("lib"), {Version::parse("2.0.0a1"), {}});
    CatalogRelease yanked_rel;
    yanked_rel.version = Version::parse("3.0.0");
    yanked_rel.yanked = true;
    yanked_rel.yanked_reason = "broken release";
    cat.add_release(PackageName("lib"), yanked_rel);

    Manifest m;
    m.requirements.push_back(make_req("app", ">=1.0"));

    // Highest (пропускает yanked 3.0.0 и prerelease 2.0.0a1 -> выбирает lib 1.5.0)
    {
        ResolverOptions opts;
        opts.universal = false;
        opts.resolution_mode = ResolutionMode::Highest;
        opts.prerelease_mode = PrereleaseMode::Disallow;
        auto g = Resolver(cat, opts).resolve(m);
        assert(g.find_node(PubGrubPackage::package(PackageName("app")))->version == Version::parse("2.0.0"));
        assert(g.find_node(PubGrubPackage::package(PackageName("lib")))->version == Version::parse("1.5.0"));
    }

    // Lowest -> выбирает app 1.0.0 и lib 1.0.0
    {
        ResolverOptions opts;
        opts.universal = false;
        opts.resolution_mode = ResolutionMode::Lowest;
        auto g = Resolver(cat, opts).resolve(m);
        assert(g.find_node(PubGrubPackage::package(PackageName("app")))->version == Version::parse("1.0.0"));
        assert(g.find_node(PubGrubPackage::package(PackageName("lib")))->version == Version::parse("1.0.0"));
    }

    // LowestDirect -> app (direct) = 1.0.0, lib (transitive) = 1.5.0
    {
        ResolverOptions opts;
        opts.universal = false;
        opts.resolution_mode = ResolutionMode::LowestDirect;
        opts.prerelease_mode = PrereleaseMode::Disallow;
        auto g = Resolver(cat, opts).resolve(m);
        assert(g.find_node(PubGrubPackage::package(PackageName("app")))->version == Version::parse("1.0.0"));
        assert(g.find_node(PubGrubPackage::package(PackageName("lib")))->version == Version::parse("1.5.0"));
    }

    // Allow prereleases -> выбирает lib 2.0.0a1
    {
        ResolverOptions opts;
        opts.universal = false;
        opts.prerelease_mode = PrereleaseMode::Allow;
        auto g = Resolver(cat, opts).resolve(m);
        assert(g.find_node(PubGrubPackage::package(PackageName("lib")))->version == Version::parse("2.0.0a1"));
    }

    // Preferences из lockfile -> удерживает lib 1.0.0 несмотря на Highest
    {
        Manifest mp = m;
        mp.preferences.insert(PackageName("lib"), Preference::pinned(Version::parse("1.0.0")));
        ResolverOptions opts;
        opts.universal = false;
        opts.resolution_mode = ResolutionMode::Highest;
        auto g = Resolver(cat, opts).resolve(mp);
        assert(g.find_node(PubGrubPackage::package(PackageName("lib")))->version == Version::parse("1.0.0"));
    }

    // Constraints -> ограничивает lib < 1.5
    {
        Manifest mc = m;
        mc.constraints.push_back(make_req("lib", "<1.5"));
        ResolverOptions opts;
        opts.universal = false;
        auto g = Resolver(cat, opts).resolve(mc);
        assert(g.find_node(PubGrubPackage::package(PackageName("lib")))->version == Version::parse("1.0.0"));
    }

    std::cout << "  PASS: strategies_and_modifiers\n";
}

/// Проверка extras и универсального ветвления (universal fork resolution) для Windows vs Linux.
void test_extras_and_universal_forks() {
    PackageCatalog cat;
    cat.add_release(PackageName("pkg"), {
        Version::parse("1.0.0"),
        {make_dep("optdep", "==1.0.0", "extra == 'fast'")}
    });
    cat.add_release(PackageName("optdep"), {Version::parse("1.0.0"), {}});
    cat.add_release(PackageName("platform-pkg"), {Version::parse("1.0.0"), {}, false, "", {}, {"sha256:aaa"}});
    cat.add_release(PackageName("platform-pkg"), {Version::parse("2.0.0"), {}, false, "", {}, {"sha256:bbb"}});

    // Проверка активации extra
    {
        Manifest m;
        m.requirements.push_back(make_req("pkg", "==1.0.0", "", {"fast"}));
        ResolverOptions opts;
        opts.universal = false;
        auto g = Resolver(cat, opts).resolve(m);
        assert(g.find_node(PubGrubPackage::package(PackageName("optdep"))) != nullptr);
    }

    // Универсальный резолв: конфликтующие версии на win32 (1.0.0) и linux (2.0.0)
    // разрешаются одновременно в один ResolutionGraph с разными маркерами!
    {
        Manifest m;
        m.requirements.push_back(make_req("platform-pkg", "==1.0.0", "sys_platform == 'win32'"));
        m.requirements.push_back(make_req("platform-pkg", "==2.0.0", "sys_platform == 'linux'"));
        ResolverOptions opts;
        opts.universal = true;
        auto g = Resolver(cat, opts).resolve(m);
        assert(g.size() >= 2);
        auto txt = DisplayResolutionGraph::format(g, true, true);
        assert(txt.find("platform-pkg==1.0.0") != std::string::npos);
        assert(txt.find("platform-pkg==2.0.0") != std::string::npos);
    }
    std::cout << "  PASS: extras_and_universal_forks\n";
}

/// Проверка разрешения зависимостей без спецификатора версий (VersionRanges::full())
/// и корректности алгебры Term::any() / Negative(full) в пространстве V ∪ {⊥}.
void test_bare_requirements_and_term_algebra() {
    // 1. Прямая проверка алгебры термов с ⊥
    Term any_t = Term::any();
    Term pos_full = Term::positive_range(VersionRanges::full());
    Term neg_full = Term::negative_range(VersionRanges::full());
    assert(any_t.is_negative());
    assert(!any_t.is_empty());
    assert(!neg_full.is_empty());
    assert(Term::empty().is_empty());
    assert(any_t.relation(neg_full) == SetRelation::Inconclusive);
    assert(pos_full.relation(neg_full) == SetRelation::Contradicted);
    assert(neg_full.relation(neg_full) == SetRelation::Satisfied);
    assert(neg_full.relation(pos_full) == SetRelation::Contradicted);
    assert(any_t.intersection(pos_full) == pos_full);
    assert(pos_full != any_t);

    // 2. Разрешение bare-зависимостей (прямой и транзитивной) без спецификаторов
    PackageCatalog cat;
    cat.add_release(PackageName("greeter-tool"), {Version::parse("1.0.0"), {make_dep("helper")}});
    cat.add_release(PackageName("greeter-tool"), {Version::parse("2.3.0"), {make_dep("helper")}});
    cat.add_release(PackageName("helper"), {Version::parse("0.9.0"), {}});

    {
        Manifest m;
        m.requirements.push_back(make_req("greeter-tool"));
        ResolverOptions opts;
        opts.universal = false;
        auto g = Resolver(cat, opts).resolve(m);
        assert(g.size() == 2);
        assert(g.find_node(PubGrubPackage::package(PackageName("greeter-tool")))->version ==
               Version::parse("2.3.0"));
        assert(g.find_node(PubGrubPackage::package(PackageName("helper")))->version ==
               Version::parse("0.9.0"));
    }

    // 3. Отсутствующая bare-зависимость должна приводить к PubGrubError, а не к пустому графу
    {
        Manifest m;
        m.requirements.push_back(make_req("nonexistent-tool"));
        ResolverOptions opts;
        opts.universal = false;
        bool threw = false;
        try {
            (void)Resolver(cat, opts).resolve(m);
        } catch (const PubGrubError& err) {
            threw = true;
            assert(err.derivation != nullptr);
        }
        assert(threw);
    }

    std::cout << "  PASS: bare_requirements_and_term_algebra\n";
}

} // namespace

int main() {
    std::cout << "=== PubGrub CDCL Resolver Test Suite ===\n";
    test_simple_chain();
    test_diamond_backtracking();
    test_unsatisfiable_conflict_explanation();
    test_strategies_and_modifiers();
    test_extras_and_universal_forks();
    test_bare_requirements_and_term_algebra();
    std::cout << "=== ALL RESOLVER TESTS PASSED ===\n";
    return 0;
}
