#include "yv/pep440.hpp"
#include <iostream>
#include <cassert>
#include <string>
#include <vector>

using namespace yv;

// ================================================================
// PEP 440 Version Parsing Tests
// ================================================================

void test_parse_simple() {
    assert(Version::parse("1.0.0").to_string() == "1.0.0");
    assert(Version::parse("0.1.0").to_string() == "0.1.0");
    assert(Version::parse("2.7.18").to_string() == "2.7.18");
    assert(Version::parse("3.12.1").to_string() == "3.12.1");
    assert(Version::parse("2024.1.0").to_string() == "2024.1.0");
    std::cout << "  PASS: parse_simple" << std::endl;
}

void test_parse_epoch() {
    assert(Version::parse("1!1.0.0").to_string() == "1!1.0.0");
    assert(Version::parse("2!2.0.0").to_string() == "2!2.0.0");
    std::cout << "  PASS: parse_epoch" << std::endl;
}

void test_parse_prerelease() {
    assert(Version::parse("1.0a1").to_string() == "1.0a1");
    assert(Version::parse("1.0b2").to_string() == "1.0b2");
    assert(Version::parse("1.0rc3").to_string() == "1.0rc3");
    assert(Version::parse("1.0.0alpha1").to_string() == "1.0.0a1");
    assert(Version::parse("1.0.0beta2").to_string() == "1.0.0b2");
    assert(Version::parse("1.0.0rc1").to_string() == "1.0.0rc1");
    std::cout << "  PASS: parse_prerelease" << std::endl;
}

void test_parse_post() {
    assert(Version::parse("1.0.post1").to_string() == "1.0.post1");
    assert(Version::parse("1.0.0post1").to_string() == "1.0.0.post1");
    assert(Version::parse("1.0-1").to_string() == "1.0.post1");  // implicit post
    std::cout << "  PASS: parse_post" << std::endl;
}

void test_parse_dev() {
    assert(Version::parse("1.0.dev1").to_string() == "1.0.dev1");
    assert(Version::parse("1.0.0dev2").to_string() == "1.0.0.dev2");
    std::cout << "  PASS: parse_dev" << std::endl;
}

void test_parse_local() {
    assert(Version::parse("1.0+local").to_string() == "1.0+local");
    assert(Version::parse("1.0+ubuntu.1").to_string() == "1.0+ubuntu.1");
    assert(Version::parse("1.0+1.ubuntu").to_string() == "1.0+1.ubuntu");
    std::cout << "  PASS: parse_local" << std::endl;
}

void test_parse_combined() {
    assert(Version::parse("1.0a2.post3.dev4+local").to_string() == "1.0a2.post3.dev4+local");
    assert(Version::parse("2!2.0.0rc1.post2.dev3").to_string() == "2!2.0.0rc1.post2.dev3");
    std::cout << "  PASS: parse_combined" << std::endl;
}

void test_parse_v_prefix() {
    assert(Version::parse("v1.0").to_string() == "1.0");
    assert(Version::parse("V2.0").to_string() == "2.0");
    std::cout << "  PASS: parse_v_prefix" << std::endl;
}

// ================================================================
// Version Comparison Tests (PEP 440 total ordering)
// ================================================================

void test_compare_equal() {
    assert(Version::parse("1.0.0").to_string() == Version::parse("1.0.0").to_string());
    assert(Version::parse("1.0") == Version::parse("1.0.0"));
    assert(Version::parse("1") == Version::parse("1.0.0.0"));
    std::cout << "  PASS: compare_equal" << std::endl;
}

void test_compare_release() {
    assert(Version::parse("1.0.1") > Version::parse("1.0.0"));
    assert(Version::parse("2.0.0") > Version::parse("1.999.999"));
    assert(Version::parse("1.0.10") > Version::parse("1.0.9"));
    assert(Version::parse("1.10.0") > Version::parse("1.9.0"));
    std::cout << "  PASS: compare_release" << std::endl;
}

void test_compare_epoch() {
    assert(Version::parse("1!0.0.1") > Version::parse("0!999.0.0"));
    assert(Version::parse("2!1.0.0") > Version::parse("1!99.0.0"));
    std::cout << "  PASS: compare_epoch" << std::endl;
}

void test_compare_prerelease() {
    // Pre-release versions sort BEFORE final releases
    assert(Version::parse("1.0a1") < Version::parse("1.0"));
    assert(Version::parse("1.0b1") < Version::parse("1.0"));
    assert(Version::parse("1.0rc1") < Version::parse("1.0"));
    // Alpha < Beta < RC
    assert(Version::parse("1.0a1") < Version::parse("1.0b1"));
    assert(Version::parse("1.0b1") < Version::parse("1.0rc1"));
    // Within same kind, higher number = newer
    assert(Version::parse("1.0a2") > Version::parse("1.0a1"));
    assert(Version::parse("1.0rc3") > Version::parse("1.0rc1"));
    std::cout << "  PASS: compare_prerelease" << std::endl;
}

void test_compare_post() {
    // Post-release versions sort AFTER final releases
    assert(Version::parse("1.0.post1") > Version::parse("1.0"));
    assert(Version::parse("1.0.post2") > Version::parse("1.0.post1"));
    std::cout << "  PASS: compare_post" << std::endl;
}

void test_compare_dev() {
    // Dev versions sort BEFORE non-dev
    assert(Version::parse("1.0.dev1") < Version::parse("1.0"));
    assert(Version::parse("1.0.dev2") > Version::parse("1.0.dev1"));
    std::cout << "  PASS: compare_dev" << std::endl;
}

void test_compare_local() {
    // Local versions sort AFTER the base version
    assert(Version::parse("1.0+local") > Version::parse("1.0"));
    assert(Version::parse("1.0+1") > Version::parse("1.0+local"));  // numeric > string
    assert(Version::parse("1.0+1.1") > Version::parse("1.0+1.0"));
    std::cout << "  PASS: compare_local" << std::endl;
}

// ================================================================
// VersionSpecifier Tests
// ================================================================

void test_spec_exact() {
    auto spec = VersionSpecifier::parse("==1.0.0");
    assert(spec.contains(Version::parse("1.0.0")));
    assert(!spec.contains(Version::parse("1.0.1")));
    assert(!spec.contains(Version::parse("0.9.0")));
    std::cout << "  PASS: spec_exact" << std::endl;
}

void test_spec_not_equal() {
    auto spec = VersionSpecifier::parse("!=1.0.0");
    assert(!spec.contains(Version::parse("1.0.0")));
    assert(spec.contains(Version::parse("1.0.1")));
    assert(spec.contains(Version::parse("2.0.0")));
    std::cout << "  PASS: spec_not_equal" << std::endl;
}

void test_spec_greater() {
    auto spec = VersionSpecifier::parse(">1.0.0");
    assert(spec.contains(Version::parse("1.0.1")));
    assert(spec.contains(Version::parse("2.0.0")));
    assert(!spec.contains(Version::parse("1.0.0")));
    assert(!spec.contains(Version::parse("0.9.0")));
    std::cout << "  PASS: spec_greater" << std::endl;
}

void test_spec_less() {
    auto spec = VersionSpecifier::parse("<1.0.0");
    assert(spec.contains(Version::parse("0.9.0")));
    assert(spec.contains(Version::parse("0.0.1")));
    assert(!spec.contains(Version::parse("1.0.0")));
    assert(!spec.contains(Version::parse("2.0.0")));
    std::cout << "  PASS: spec_less" << std::endl;
}

void test_spec_greater_equal() {
    auto spec = VersionSpecifier::parse(">=1.0.0");
    assert(spec.contains(Version::parse("1.0.0")));
    assert(spec.contains(Version::parse("1.0.1")));
    assert(spec.contains(Version::parse("2.0.0")));
    assert(!spec.contains(Version::parse("0.9.0")));
    std::cout << "  PASS: spec_greater_equal" << std::endl;
}

void test_spec_less_equal() {
    auto spec = VersionSpecifier::parse("<=1.0.0");
    assert(spec.contains(Version::parse("0.9.0")));
    assert(spec.contains(Version::parse("1.0.0")));
    assert(!spec.contains(Version::parse("1.0.1")));
    assert(!spec.contains(Version::parse("2.0.0")));
    std::cout << "  PASS: spec_less_equal" << std::endl;
}

void test_spec_tilde_equal() {
    // По PEP 440 ~=X.Y означает >=X.Y, ==X.* (т.е. < (X+1).0)
    auto spec = VersionSpecifier::parse("~=1.2");
    assert(spec.contains(Version::parse("1.2.0")));
    assert(spec.contains(Version::parse("1.2.99")));
    assert(spec.contains(Version::parse("1.3.0")));
    assert(!spec.contains(Version::parse("2.0.0")));
    assert(!spec.contains(Version::parse("1.1.0")));
    std::cout << "  PASS: spec_tilde_equal" << std::endl;
}

void test_spec_compatible_release() {
    auto spec = VersionSpecifier::parse("~=1.4.2");
    assert(spec.contains(Version::parse("1.4.2")));
    assert(spec.contains(Version::parse("1.4.99")));
    assert(!spec.contains(Version::parse("1.5.0")));
    assert(!spec.contains(Version::parse("1.4.1")));
    std::cout << "  PASS: spec_compatible_release" << std::endl;
}

void test_spec_arbitrary_equality() {
    auto spec = VersionSpecifier::parse("===1.0.0");
    assert(spec.contains(Version::parse("1.0.0")));
    // === compares string representations exactly
    assert(!spec.contains(Version::parse("1.0")));  // different string
    std::cout << "  PASS: spec_arbitrary_equality" << std::endl;
}

void test_spec_star() {
    auto spec = VersionSpecifier::parse("==1.2.*");
    assert(spec.contains(Version::parse("1.2.0")));
    assert(spec.contains(Version::parse("1.2.99")));
    assert(!spec.contains(Version::parse("1.3.0")));
    assert(!spec.contains(Version::parse("1.1.0")));
    std::cout << "  PASS: spec_star" << std::endl;
}

void test_spec_not_star() {
    auto spec = VersionSpecifier::parse("!=1.2.*");
    assert(!spec.contains(Version::parse("1.2.0")));
    assert(spec.contains(Version::parse("1.3.0")));
    std::cout << "  PASS: spec_not_star" << std::endl;
}

// ================================================================
// VersionSpecifiers (comma-separated) Tests
// ================================================================

void test_specs_multi() {
    auto specs = VersionSpecifiers::parse(">=1.0, <2.0");
    assert(specs.contains(Version::parse("1.0.0")));
    assert(specs.contains(Version::parse("1.5.0")));
    assert(specs.contains(Version::parse("1.99.99")));
    assert(!specs.contains(Version::parse("0.9.0")));
    assert(!specs.contains(Version::parse("2.0.0")));
    std::cout << "  PASS: specs_multi" << std::endl;
}

void test_specs_triple() {
    auto specs = VersionSpecifiers::parse(">=1.0, !=1.5.0, <2.0");
    assert(specs.contains(Version::parse("1.0.0")));
    assert(!specs.contains(Version::parse("1.5.0")));  // excluded
    assert(specs.contains(Version::parse("1.5.1")));
    assert(!specs.contains(Version::parse("2.0.0")));
    std::cout << "  PASS: specs_triple" << std::endl;
}

void test_specs_with_spaces() {
    auto specs = VersionSpecifiers::parse("  >=  1.0  ,  <  2.0  ");
    assert(specs.contains(Version::parse("1.5.0")));
    std::cout << "  PASS: specs_with_spaces" << std::endl;
}

// ================================================================
// Edge Cases and Error Handling
// ================================================================

void test_edge_padding_zeros() {
    assert(Version::parse("1.0") == Version::parse("1.0.0"));
    assert(Version::parse("1") == Version::parse("1.0.0.0.0"));
    std::cout << "  PASS: edge_padding_zeros" << std::endl;
}

void test_edge_large_numbers() {
    auto v = Version::parse("999999.999999.999999");
    assert(v.to_string() == "999999.999999.999999");
    std::cout << "  PASS: edge_large_numbers" << std::endl;
}

void test_edge_implicit_post() {
    // PEP 440: 1.0-1 is an implicit post-release
    auto v = Version::parse("1.0-1");
    assert(v.is_post());
    assert(v.post().value_or(0) == 1);
    std::cout << "  PASS: edge_implicit_post" << std::endl;
}

void test_edge_pre_release_numbers() {
    assert(Version::parse("1.0a0") < Version::parse("1.0a1"));
    assert(Version::parse("1.0rc0") < Version::parse("1.0rc1"));
    std::cout << "  PASS: edge_pre_release_numbers" << std::endl;
}

// ================================================================
// BumpCommand Tests
// ================================================================













// ================================================================
int main() {
    std::cout << "=== PEP 440 Test Suite ===" << std::endl;
    std::cout << std::endl;

    std::cout << "--- Parsing ---" << std::endl;
    test_parse_simple();
    test_parse_epoch();
    test_parse_prerelease();
    test_parse_post();
    test_parse_dev();
    test_parse_local();
    test_parse_combined();
    test_parse_v_prefix();

    std::cout << "\n--- Comparison ---" << std::endl;
    test_compare_equal();
    test_compare_release();
    test_compare_epoch();
    test_compare_prerelease();
    test_compare_post();
    test_compare_dev();
    test_compare_local();

    std::cout << "\n--- Specifiers ---" << std::endl;
    test_spec_exact();
    test_spec_not_equal();
    test_spec_greater();
    test_spec_less();
    test_spec_greater_equal();
    test_spec_less_equal();
    test_spec_tilde_equal();
    test_spec_compatible_release();
    test_spec_arbitrary_equality();
    test_spec_star();
    test_spec_not_star();

    std::cout << "\n--- Multi-specifiers ---" << std::endl;
    test_specs_multi();
    test_specs_triple();
    test_specs_with_spaces();

    std::cout << "\n--- Edge Cases ---" << std::endl;
    test_edge_padding_zeros();
    test_edge_large_numbers();
    test_edge_implicit_post();
    test_edge_pre_release_numbers();

    // Bump commands not yet in header

    std::cout << "\\n=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}

