#include "yv/resolver.hpp"
// Version from resolver header
#include <iostream>
#include <cassert>
#include <string>
#include <vector>
#include <unordered_map>

using namespace yv;

void test_version_range_full() {
    auto range = VersionRange::full();
    assert(range.is_full());
    assert(range.contains(Version("1.0.0")));
    assert(range.contains(Version("999.0.0")));
    std::cout << "  PASS: full range" << std::endl;
}

void test_version_range_singleton() {
    auto range = VersionRange::singleton(Version("1.2.3"));
    assert(range.contains(Version("1.2.3")));
    assert(!range.contains(Version("1.2.4")));
    std::cout << "  PASS: singleton range" << std::endl;
}

void test_version_range_between() {
    auto range = VersionRange::between(Version("1.0"), Version("2.0"), true, false);
    assert(range.contains(Version("1.0")));
    assert(range.contains(Version("1.5")));
    assert(range.contains(Version("1.99")));
    assert(!range.contains(Version("2.0")));
    assert(!range.contains(Version("0.9")));
    std::cout << "  PASS: between range" << std::endl;
}

void test_pubgrub_package_root() {
    auto pkg = PubGrubPackage::root(std::nullopt);
    assert(pkg.is_root());
    std::cout << "  PASS: root package" << std::endl;
}

void test_pubgrub_package_python() {
    auto pkg = PubGrubPackage::python(PubGrubPython::Target);
    assert(!pkg.is_root());
    auto s = pkg.to_string();
    assert(!s.empty());
    std::cout << "  PASS: python package: " << s << std::endl;
}

void test_pubgrub_package_named() {
    auto pkg = PubGrubPackage::package(PackageName("numpy"));
    auto s = pkg.to_string();
    assert(s.find("numpy") != std::string::npos);
    std::cout << "  PASS: named package: " << s << std::endl;
}

void test_pubgrub_package_extra() {
    auto pkg = PubGrubPackage::extra(PackageName("requests"), ExtraName("security"));
    auto s = pkg.to_string();
    assert(s.find("requests") != std::string::npos);
    assert(s.find("security") != std::string::npos);
    std::cout << "  PASS: extra package: " << s << std::endl;
}

void test_pubgrub_package_group() {
    auto pkg = PubGrubPackage::group(PackageName("dev"), GroupName("testing"));
    auto s = pkg.to_string();
    assert(!s.empty());
    std::cout << "  PASS: group package: " << s << std::endl;
}

void test_pubgrub_package_equality() {
    auto a = PubGrubPackage::package(PackageName("numpy"));
    auto b = PubGrubPackage::package(PackageName("numpy"));
    assert(a == b);
    auto c = PubGrubPackage::package(PackageName("scipy"));
    assert(a != c);
    std::cout << "  PASS: package equality" << std::endl;
}

void test_version_map_create() {
    VersionMap vm;
    assert(vm.empty());
    assert(vm.size() == 0);
    std::cout << "  PASS: empty VersionMap" << std::endl;
}

void test_version_map_add() {
    VersionMap vm;
    vm.add_version(Version("1.0.0"));
    vm.add_version(Version("2.0.0"));
    vm.add_version(Version("1.5.0"));
    assert(vm.size() == 3);
    std::cout << "  PASS: add versions" << std::endl;
}

void test_version_map_latest_stable() {
    VersionMap vm;
    vm.add_version(Version("1.0.0"));
    vm.add_version(Version("3.0.0"));
    vm.add_version(Version("2.0.0"));
    auto latest = vm.latest_stable();
    assert(latest.has_value());
    assert(latest->str() == "3.0.0");
    std::cout << "  PASS: latest stable" << std::endl;
}

void test_version_map_earliest() {
    VersionMap vm;
    vm.add_version(Version("3.0.0"));
    vm.add_version(Version("1.0.0"));
    vm.add_version(Version("2.0.0"));
    auto earliest = vm.earliest();
    assert(earliest.has_value());
    assert(earliest->str() == "1.0.0");
    std::cout << "  PASS: earliest version" << std::endl;
}

void test_version_map_matching() {
    VersionMap vm;
    vm.add_version(Version("1.0.0"));
    vm.add_version(Version("2.0.0"));
    vm.add_version(Version("3.0.0"));
    auto range = VersionRange::between(Version("1.5"), Version("2.5"));
    auto matching = vm.matching_versions(range);
    assert(matching.size() == 1);
    assert(matching[0].str() == "2.0.0");
    std::cout << "  PASS: matching versions" << std::endl;
}

void test_version_map_yanked() {
    VersionMap vm;
    vm.add_version(Version("1.0.0"), true);   // yanked
    vm.add_version(Version("1.1.0"), false);
    auto latest = vm.latest_stable();
    assert(latest.has_value());
    assert(latest->str() == "1.1.0");
    std::cout << "  PASS: yanked version skipped" << std::endl;
}

void test_version_map_filter() {
    VersionMap vm;
    vm.add_version(Version("1.0.0"));
    vm.add_version(Version("2.0.0"));
    vm.add_version(Version("3.0.0"));
    auto filtered = vm.filter([](const VersionMap::VersionEntry& e) {
        return e.version.str() >= "2.0.0";
    });
    assert(filtered.size() == 2);
    std::cout << "  PASS: version filter" << std::endl;
}

void test_version_map_merge() {
    VersionMap a;
    a.add_version(Version("1.0.0"));
    a.add_version(Version("2.0.0"));
    VersionMap b;
    b.add_version(Version("2.5.0"));
    b.add_version(Version("3.0.0"));
    auto merged = VersionMap::merge(a, b);
    assert(merged.size() == 4);
    std::cout << "  PASS: merge VersionMaps" << std::endl;
}

void test_candidate_selector_highest() {
    VersionMap vm;
    vm.add_version(Version("1.0.0"));
    vm.add_version(Version("3.0.0"));
    vm.add_version(Version("2.0.0"));
    CandidateSelector cs;
    auto selected = cs.select(vm, VersionRange::full(), ResolutionMode::Highest, PrereleaseMode::Disallow);
    assert(selected.has_value());
    assert(selected->str() == "3.0.0");
    std::cout << "  PASS: select highest" << std::endl;
}

void test_candidate_selector_lowest() {
    VersionMap vm;
    vm.add_version(Version("3.0.0"));
    vm.add_version(Version("1.0.0"));
    vm.add_version(Version("2.0.0"));
    CandidateSelector cs;
    auto selected = cs.select(vm, VersionRange::full(), ResolutionMode::Lowest, PrereleaseMode::Disallow);
    assert(selected.has_value());
    assert(selected->str() == "1.0.0");
    std::cout << "  PASS: select lowest" << std::endl;
}

void test_candidate_selector_no_match() {
    VersionMap vm;
    vm.add_version(Version("3.0.0"));
    vm.add_version(Version("4.0.0"));
    CandidateSelector cs;
    auto range = VersionRange::singleton(Version("2.0.0"));
    auto selected = cs.select(vm, range, ResolutionMode::Highest, PrereleaseMode::Disallow);
    assert(!selected.has_value());
    std::cout << "  PASS: no matching version" << std::endl;
}

void test_lock_empty() {
    Lock lock;
    assert(lock.packages().empty());
    std::cout << "  PASS: empty lock" << std::endl;
}

void test_lock_add_package() {
    Lock lock;
    LockPackage lp;
    lp.name = PackageName("numpy");
    lp.version = Version("1.26.0");
    lp.url = "https://pypi.org";
    lock.add_package(std::move(lp));
    assert(lock.packages().size() == 1);
    assert(lock.packages()[0].name.str() == "numpy");
    std::cout << "  PASS: lock add package" << std::endl;
}

void test_resolve_error() {
    ResolveError e(ResolveError::Kind::NoSolution, "test error");
    assert(e.kind() == ResolveError::Kind::NoSolution);
    assert(std::string(e.what()).find("test error") != std::string::npos);
    std::cout << "  PASS: resolve error" << std::endl;
}

void test_no_solution_error() {
    NoSolutionError e("no solution", {"hint 1", "hint 2"});
    assert(e.hints().size() == 2);
    assert(e.hints()[0] == "hint 1");
    std::cout << "  PASS: no solution error with hints" << std::endl;
}

// ================================================================
int main() {
    std::cout << "=== Resolver Test Suite ===" << std::endl;
    std::cout << std::endl;

    std::cout << "--- VersionRange ---" << std::endl;
    test_version_range_full();
    test_version_range_singleton();
    test_version_range_between();

    std::cout << "\n--- PubGrubPackage ---" << std::endl;
    test_pubgrub_package_root();
    test_pubgrub_package_python();
    test_pubgrub_package_named();
    test_pubgrub_package_extra();
    test_pubgrub_package_group();
    test_pubgrub_package_equality();

    std::cout << "\n--- VersionMap ---" << std::endl;
    test_version_map_create();
    test_version_map_add();
    test_version_map_latest_stable();
    test_version_map_earliest();
    test_version_map_matching();
    test_version_map_yanked();
    test_version_map_filter();
    test_version_map_merge();

    std::cout << "\n--- CandidateSelector ---" << std::endl;
    test_candidate_selector_highest();
    test_candidate_selector_lowest();
    test_candidate_selector_no_match();

    std::cout << "\n--- Lock ---" << std::endl;
    test_lock_empty();
    test_lock_add_package();

    std::cout << "\n--- Errors ---" << std::endl;
    test_resolve_error();
    test_no_solution_error();

    std::cout << "\n=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
