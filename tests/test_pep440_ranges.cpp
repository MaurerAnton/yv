#include "yv/pep440.hpp"

#include <cassert>
#include <iostream>
#include <string>
#include <unordered_set>
#include <vector>

using namespace yv;

namespace {

/// Проверка полного строгого порядка PEP 440 на канонической цепочке версий.
void test_pep440_total_ordering() {
    const std::vector<std::string> ordered = {
        "0.9",
        "1.0.dev0",
        "1.0.dev1",
        "1.0a0.dev0",
        "1.0a0",
        "1.0a0.post0.dev0",
        "1.0a0.post0",
        "1.0a1",
        "1.0b0",
        "1.0rc0",
        "1.0rc1",
        "1.0",
        "1.0+abc.5",
        "1.0+abc.7",
        "1.0+5",
        "1.0.post0.dev0",
        "1.0.post0",
        "1.0.post1",
        "1.0.post1+local",
        "1.0.1.dev0",
        "1.0.1",
        "1!0.1",
        "2!0.0.1",
    };

    std::vector<Version> parsed;
    for (const auto& s : ordered) parsed.push_back(Version::parse(s));

    for (size_t i = 0; i < parsed.size(); ++i) {
        assert(parsed[i] == parsed[i]);
        for (size_t j = i + 1; j < parsed.size(); ++j) {
            assert(parsed[i] < parsed[j]);
            assert(parsed[j] > parsed[i]);
            assert(parsed[i] != parsed[j]);
        }
    }

    // Проверка согласованности operator== и std::hash при разном числе нулей
    Version v1 = Version::parse("1.0");
    Version v2 = Version::parse("1.0.0");
    Version v3 = Version::parse("1.0.0.0");
    assert(v1 == v2 && v2 == v3);
    assert(std::hash<Version>{}(v1) == std::hash<Version>{}(v2));
    assert(std::hash<Version>{}(v2) == std::hash<Version>{}(v3));

    std::unordered_set<Version> uniq{v1, v2, v3};
    assert(uniq.size() == 1);
    std::cout << "  PASS: pep440_total_ordering\n";
}

/// Проверка законов булевой алгебры VersionRanges (де Морган, инволюция дополнения, дистрибутивность).
void test_version_ranges_algebra() {
    auto r1 = VersionRanges::from_specifiers(VersionSpecifiers::parse(">=1.0, <2.0"));
    auto r2 = VersionRanges::from_specifiers(VersionSpecifiers::parse(">=1.5, <3.0"));
    auto r3 = VersionRanges::from_specifiers(VersionSpecifiers::parse("!=1.5, !=2.5"));

    // Инволюция дополнения
    assert(r1.complement().complement() == r1);
    assert(r2.complement().complement() == r2);
    assert(r3.complement().complement() == r3);
    assert(VersionRanges::empty().complement() == VersionRanges::full());
    assert(VersionRanges::full().complement() == VersionRanges::empty());

    // Законы де Моргана
    assert(r1.union_with(r2).complement() == r1.complement().intersection(r2.complement()));
    assert(r1.intersection(r2).complement() == r1.complement().union_with(r2.complement()));

    // Коммутативность и ассоциативность
    assert(r1.union_with(r2) == r2.union_with(r1));
    assert(r1.intersection(r2) == r2.intersection(r1));
    assert(r1.intersection(r2).intersection(r3) == r1.intersection(r2.intersection(r3)));

    // Подмножества и непересекаемость
    auto inter = r1.intersection(r2);
    assert(inter.is_subset(r1));
    assert(inter.is_subset(r2));
    assert(r1.is_disjoint(r1.complement()));
    assert(!r1.is_disjoint(r2));

    // Одиночная версия (singleton)
    auto s = VersionRanges::singleton(Version::parse("2.3.4"));
    assert(s.only_version().has_value());
    assert(*s.only_version() == Version::parse("2.3.4"));
    assert(s.contains(Version::parse("2.3.4")));
    assert(!s.contains(Version::parse("2.3.5")));

    // Проверка is_compatible_with на VersionSpecifiers (без стубов)
    assert(VersionSpecifiers::parse(">=1.0, <2.0").is_compatible_with(VersionSpecifiers::parse(">=1.5, <3.0")));
    assert(!VersionSpecifiers::parse(">=2.0").is_compatible_with(VersionSpecifiers::parse("<2.0")));
    assert(!VersionSpecifiers::parse("==1.5").is_compatible_with(VersionSpecifiers::parse("!=1.5")));
    std::cout << "  PASS: version_ranges_algebra\n";
}

/// Матрица эквивалентности: VersionRanges::from_specifiers(s).contains(v) == s.contains(v).
void test_specifier_range_equivalence_matrix() {
    const std::vector<std::string> versions = {
        "0.0.1", "0.9", "1.0.dev0", "1.0a1.dev0", "1.0a1", "1.0a1.post1",
        "1.0a2", "1.0b1", "1.0rc1", "1.0", "1.0+local", "1.0+1",
        "1.0.post0", "1.0.post1", "1.0.post1+abc", "1.0.1",
        "1.2.dev0", "1.2a1", "1.2", "1.2.0", "1.2.3", "1.2.99+foo",
        "1.3.dev0", "1.3a1", "1.3.0", "1.4.1", "1.4.2", "1.4.9", "1.5.0",
        "2.0.dev0", "2.0a1", "2.0", "2.0.post1", "2.1", "1!1.0", "1!1.2.3",
    };

    const std::vector<std::string> specs = {
        "",
        "==1.0", "==1.0.0", "==1.0+local", "!=1.0", "!=1.0+local",
        "==1.2.*", "!=1.2.*", "==1!1.2.*",
        "~=1.2", "~=1.4.2", "~=1.0",
        "<1.0", "<=1.0", ">1.0", ">=1.0",
        "<1.0a1", "<=1.0a1", ">1.0a1", ">=1.0a1",
        "<1.0.post1", ">1.0.post1", "<1.0.dev0", ">1.0.dev0",
        ">=1.0, <2.0", ">=1.0, !=1.2.*, <2.0", ">=1.2, <=1.4.2, !=1.3.0",
        ">1.0, <1.5.0", ">=1.0a1, <1.0.post1", ">=1!0.0, <2!0.0",
    };

    std::vector<Version> parsed_versions;
    for (const auto& vs : versions) parsed_versions.push_back(Version::parse(vs));

    size_t checks = 0;
    for (const auto& ss : specs) {
        auto sp = VersionSpecifiers::parse(ss);
        auto rg = VersionRanges::from_specifiers(sp);
        for (const auto& v : parsed_versions) {
            bool expected = sp.contains(v);
            bool actual = rg.contains(v);
            if (expected != actual) {
                std::cerr << "MISMATCH for spec '" << ss << "' and version '" << v.to_string()
                          << "': spec=" << expected << " range=" << actual
                          << " (ranges=" << rg.to_string() << ")\n";
                assert(expected == actual);
            }
            ++checks;
        }
    }
    std::cout << "  PASS: specifier_range_equivalence_matrix (" << checks << " pairs)\n";
}

/// Проверка bump_version (для `yv version --bump`).
void test_bump_version() {
    auto v = Version::parse("1.2.3");
    assert(bump_version(v, BumpCommand::Major) == Version::parse("2.0.0"));
    assert(bump_version(v, BumpCommand::Minor) == Version::parse("1.3.0"));
    assert(bump_version(v, BumpCommand::Patch) == Version::parse("1.2.4"));
    assert(bump_version(v, BumpCommand::Alpha) == Version::parse("1.2.3a1"));
    assert(bump_version(Version::parse("1.2.3a1"), BumpCommand::Alpha) == Version::parse("1.2.3a2"));
    assert(bump_version(Version::parse("1.2.3a2"), BumpCommand::Beta) == Version::parse("1.2.3b1"));
    assert(bump_version(Version::parse("1.2.3b1"), BumpCommand::Rc) == Version::parse("1.2.3rc1"));
    assert(bump_version(Version::parse("1.2.3rc1"), BumpCommand::Stable) == Version::parse("1.2.3"));
    assert(bump_version(v, BumpCommand::Post) == Version::parse("1.2.3.post1"));
    assert(bump_version(v, BumpCommand::Dev) == Version::parse("1.2.3.dev1"));
    std::cout << "  PASS: bump_version\n";
}

} // namespace

int main() {
    std::cout << "=== PEP 440 & VersionRanges Test Suite ===\n";
    test_pep440_total_ordering();
    test_version_ranges_algebra();
    test_specifier_range_equivalence_matrix();
    test_bump_version();
    std::cout << "=== ALL PEP 440 RANGES TESTS PASSED ===\n";
    return 0;
}
