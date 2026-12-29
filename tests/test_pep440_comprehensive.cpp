#include "yv/pep440.hpp"
#include <iostream>
#include <cassert>
#include <string>

using namespace yv;

void test_001_parse_1_0_0() {
    assert(Version::parse("1.0.0").to_string() == "1.0.0");
    std::cout << "  PASS: parse_1_0_0" << std::endl;
}

void test_002_parse_0_0_0() {
    assert(Version::parse("0.0.0").to_string() == "0.0.0");
    std::cout << "  PASS: parse_0_0_0" << std::endl;
}

void test_003_parse_major_1() {
    assert(Version::parse("1").to_string() == "1");
    std::cout << "  PASS: parse_major_1" << std::endl;
}

void test_004_parse_major_2024() {
    assert(Version::parse("2024").to_string() == "2024");
    std::cout << "  PASS: parse_major_2024" << std::endl;
}

void test_005_parse_two_seg() {
    assert(Version::parse("1.2").to_string() == "1.2");
    std::cout << "  PASS: parse_two_seg" << std::endl;
}

void test_006_parse_four_seg() {
    assert(Version::parse("1.2.3.4").to_string() == "1.2.3.4");
    std::cout << "  PASS: parse_four_seg" << std::endl;
}

void test_007_parse_epoch_1() {
    assert(Version::parse("1!1.0.0").to_string() == "1!1.0.0");
    std::cout << "  PASS: parse_epoch_1" << std::endl;
}

void test_008_parse_epoch_999() {
    assert(Version::parse("999!1.0").to_string() == "999!1.0");
    std::cout << "  PASS: parse_epoch_999" << std::endl;
}

void test_009_parse_v_prefix() {
    assert(Version::parse("v1.0").to_string() == "1.0");
    std::cout << "  PASS: parse_v_prefix" << std::endl;
}

void test_010_parse_alpha_a1() {
    assert(Version::parse("1.0a1").to_string() == "1.0a1");
    std::cout << "  PASS: parse_alpha_a1" << std::endl;
}

void test_011_parse_beta_b2() {
    assert(Version::parse("1.0b2").to_string() == "1.0b2");
    std::cout << "  PASS: parse_beta_b2" << std::endl;
}

void test_012_parse_rc_rc3() {
    assert(Version::parse("1.0rc3").to_string() == "1.0rc3");
    std::cout << "  PASS: parse_rc_rc3" << std::endl;
}

void test_013_parse_post_dot() {
    assert(Version::parse("1.0.post1").to_string() == "1.0.post1");
    std::cout << "  PASS: parse_post_dot" << std::endl;
}

void test_014_parse_post_implicit() {
    assert(Version::parse("1.0-1").to_string() == "1.0.post1");
    std::cout << "  PASS: parse_post_implicit" << std::endl;
}

void test_015_parse_dev_dot() {
    assert(Version::parse("1.0.dev1").to_string() == "1.0.dev1");
    std::cout << "  PASS: parse_dev_dot" << std::endl;
}

void test_016_parse_local_simple() {
    assert(Version::parse("1.0+local").to_string() == "1.0+local");
    std::cout << "  PASS: parse_local_simple" << std::endl;
}

void test_017_parse_local_ubuntu() {
    assert(Version::parse("1.0+ubuntu.1").to_string() == "1.0+ubuntu.1");
    std::cout << "  PASS: parse_local_ubuntu" << std::endl;
}

void test_018_parse_combined() {
    assert(Version::parse("1.0a2.post3.dev4+local").to_string() == "1.0a2.post3.dev4+local");
    std::cout << "  PASS: parse_combined" << std::endl;
}

void test_019_cmp_equal() {
    assert(Version::parse("1.0") == Version::parse("1.0.0"));
    std::cout << "  PASS: cmp_equal" << std::endl;
}

void test_020_cmp_release_gt() {
    assert(Version::parse("1.0.1") > Version::parse("1.0.0"));
    std::cout << "  PASS: cmp_release_gt" << std::endl;
}

void test_021_cmp_major_gt() {
    assert(Version::parse("2.0.0") > Version::parse("1.999.999"));
    std::cout << "  PASS: cmp_major_gt" << std::endl;
}

void test_022_cmp_minor_gt() {
    assert(Version::parse("1.10.0") > Version::parse("1.9.0"));
    std::cout << "  PASS: cmp_minor_gt" << std::endl;
}

void test_023_cmp_patch_gt() {
    assert(Version::parse("1.0.10") > Version::parse("1.0.9"));
    std::cout << "  PASS: cmp_patch_gt" << std::endl;
}

void test_024_cmp_epoch_dominates() {
    assert(Version::parse("1!0.1") > Version::parse("0!999.999"));
    std::cout << "  PASS: cmp_epoch_dominates" << std::endl;
}

void test_025_cmp_pre_lt_final() {
    assert(Version::parse("1.0a1") < Version::parse("1.0"));
    std::cout << "  PASS: cmp_pre_lt_final" << std::endl;
}

void test_026_cmp_alpha_lt_beta() {
    assert(Version::parse("1.0a1") < Version::parse("1.0b1"));
    std::cout << "  PASS: cmp_alpha_lt_beta" << std::endl;
}

void test_027_cmp_beta_lt_rc() {
    assert(Version::parse("1.0b1") < Version::parse("1.0rc1"));
    std::cout << "  PASS: cmp_beta_lt_rc" << std::endl;
}

void test_028_cmp_post_gt_final() {
    assert(Version::parse("1.0.post1") > Version::parse("1.0"));
    std::cout << "  PASS: cmp_post_gt_final" << std::endl;
}

void test_029_cmp_dev_lt_final() {
    assert(Version::parse("1.0.dev1") < Version::parse("1.0"));
    std::cout << "  PASS: cmp_dev_lt_final" << std::endl;
}

void test_030_cmp_local_gt_base() {
    assert(Version::parse("1.0+1") > Version::parse("1.0"));
    std::cout << "  PASS: cmp_local_gt_base" << std::endl;
}

void test_031_cmp_local_num_order() {
    assert(Version::parse("1.0+2") > Version::parse("1.0+1"));
    std::cout << "  PASS: cmp_local_num_order" << std::endl;
}

void test_032_spec_eq_match() {
    assert(VersionSpecifier::parse("==1.0.0").contains(Version::parse("1.0.0")));
    std::cout << "  PASS: spec_eq_match" << std::endl;
}

void test_033_spec_eq_nomatch() {
    assert(!VersionSpecifier::parse("==1.0.0").contains(Version::parse("1.0.1")));
    std::cout << "  PASS: spec_eq_nomatch" << std::endl;
}

void test_034_spec_ne_match() {
    assert(VersionSpecifier::parse("!=1.0.0").contains(Version::parse("2.0.0")));
    std::cout << "  PASS: spec_ne_match" << std::endl;
}

void test_035_spec_gt_match() {
    assert(VersionSpecifier::parse(">1.0.0").contains(Version::parse("2.0.0")));
    std::cout << "  PASS: spec_gt_match" << std::endl;
}

void test_036_spec_lt_match() {
    assert(VersionSpecifier::parse("<1.0.0").contains(Version::parse("0.9.0")));
    std::cout << "  PASS: spec_lt_match" << std::endl;
}

void test_037_spec_ge_match() {
    assert(VersionSpecifier::parse(">=1.0.0").contains(Version::parse("1.0.0")));
    std::cout << "  PASS: spec_ge_match" << std::endl;
}

void test_038_spec_le_match() {
    assert(VersionSpecifier::parse("<=1.0.0").contains(Version::parse("0.9.0")));
    std::cout << "  PASS: spec_le_match" << std::endl;
}

void test_039_spec_tilde_match() {
    assert(VersionSpecifier::parse("~=1.2").contains(Version::parse("1.2.99")));
    std::cout << "  PASS: spec_tilde_match" << std::endl;
}

void test_040_spec_tilde_nomatch() {
    // По PEP 440 ~=1.2.0 эквивалентен >=1.2.0, ==1.2.*, а ~=1.2 эквивалентен >=1.2, ==1.*
    assert(!VersionSpecifier::parse("~=1.2.0").contains(Version::parse("1.3.0")));
    assert(!VersionSpecifier::parse("~=1.2").contains(Version::parse("2.0.0")));
    std::cout << "  PASS: spec_tilde_nomatch" << std::endl;
}

void test_041_spec_star_match() {
    assert(VersionSpecifier::parse("==1.2.*").contains(Version::parse("1.2.99")));
    std::cout << "  PASS: spec_star_match" << std::endl;
}

void test_042_spec_star_nomatch() {
    assert(!VersionSpecifier::parse("==1.2.*").contains(Version::parse("1.3.0")));
    std::cout << "  PASS: spec_star_nomatch" << std::endl;
}

void test_043_specs_range() {
    assert(VersionSpecifiers::parse(">=1.0,<2.0").contains(Version::parse("1.5.0")));
    std::cout << "  PASS: specs_range" << std::endl;
}

void test_044_specs_range_low() {
    assert(!VersionSpecifiers::parse(">=1.0,<2.0").contains(Version::parse("0.9.0")));
    std::cout << "  PASS: specs_range_low" << std::endl;
}

void test_045_specs_range_high() {
    assert(!VersionSpecifiers::parse(">=1.0,<2.0").contains(Version::parse("2.0.0")));
    std::cout << "  PASS: specs_range_high" << std::endl;
}

void test_046_specs_triple() {
    assert(VersionSpecifiers::parse(">=1.0,!=1.5,<2.0").contains(Version::parse("1.6.0")));
    std::cout << "  PASS: specs_triple" << std::endl;
}

void test_047_specs_triple_excl() {
    assert(!VersionSpecifiers::parse(">=1.0,!=1.5,<2.0").contains(Version::parse("1.5.0")));
    std::cout << "  PASS: specs_triple_excl" << std::endl;
}

void test_048_is_pre() {
    assert(Version::parse("1.0a1").is_pre());
    std::cout << "  PASS: is_pre" << std::endl;
}

void test_049_is_dev() {
    assert(Version::parse("1.0.dev1").is_dev());
    std::cout << "  PASS: is_dev" << std::endl;
}

void test_050_is_post() {
    assert(Version::parse("1.0.post1").is_post());
    std::cout << "  PASS: is_post" << std::endl;
}

void test_051_is_stable() {
    assert(Version::parse("1.0.0").is_stable());
    std::cout << "  PASS: is_stable" << std::endl;
}

int main() {
    std::cout << "=== PEP 440 Comprehensive (51 tests) ===" << std::endl;
    test_001_parse_1_0_0();
    test_002_parse_0_0_0();
    test_003_parse_major_1();
    test_004_parse_major_2024();
    test_005_parse_two_seg();
    test_006_parse_four_seg();
    test_007_parse_epoch_1();
    test_008_parse_epoch_999();
    test_009_parse_v_prefix();
    test_010_parse_alpha_a1();
    test_011_parse_beta_b2();
    test_012_parse_rc_rc3();
    test_013_parse_post_dot();
    test_014_parse_post_implicit();
    test_015_parse_dev_dot();
    test_016_parse_local_simple();
    test_017_parse_local_ubuntu();
    test_018_parse_combined();
    test_019_cmp_equal();
    test_020_cmp_release_gt();
    test_021_cmp_major_gt();
    test_022_cmp_minor_gt();
    test_023_cmp_patch_gt();
    test_024_cmp_epoch_dominates();
    test_025_cmp_pre_lt_final();
    test_026_cmp_alpha_lt_beta();
    test_027_cmp_beta_lt_rc();
    test_028_cmp_post_gt_final();
    test_029_cmp_dev_lt_final();
    test_030_cmp_local_gt_base();
    test_031_cmp_local_num_order();
    test_032_spec_eq_match();
    test_033_spec_eq_nomatch();
    test_034_spec_ne_match();
    test_035_spec_gt_match();
    test_036_spec_lt_match();
    test_037_spec_ge_match();
    test_038_spec_le_match();
    test_039_spec_tilde_match();
    test_040_spec_tilde_nomatch();
    test_041_spec_star_match();
    test_042_spec_star_nomatch();
    test_043_specs_range();
    test_044_specs_range_low();
    test_045_specs_range_high();
    test_046_specs_triple();
    test_047_specs_triple_excl();
    test_048_is_pre();
    test_049_is_dev();
    test_050_is_post();
    test_051_is_stable();
    std::cout << "\n=== ALL 51 TESTS PASSED ===" << std::endl;
    return 0;
}