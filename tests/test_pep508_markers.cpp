#include "yv/pep508.hpp"
#include "yv/normalize.hpp"

#include <cassert>
#include <iostream>
#include <string>
#include <vector>

using namespace yv;

namespace {

void test_marker_algebra_contradictions_and_tautologies() {
    // Противоречия версий
    auto m1 = MarkerTree::parse("python_version < '3.8' and python_version >= '3.9'");
    assert(m1.is_false());

    // Тавтологии версий
    auto m2 = MarkerTree::parse("python_version < '3.8' or python_version >= '3.8'");
    assert(m2.is_true());

    // Взаимоисключающие платформы и импликации (win32 -> nt / Windows, linux -> posix / Linux)
    assert(MarkerTree::parse("sys_platform == 'win32' and sys_platform == 'linux'").is_false());
    assert(MarkerTree::parse("sys_platform == 'win32' and os_name == 'posix'").is_false());
    assert(MarkerTree::parse("sys_platform == 'linux' and os_name == 'nt'").is_false());
    assert(MarkerTree::parse("sys_platform == 'darwin' and platform_system == 'Windows'").is_false());

    // Непересекаемость и логическое следование (implies)
    auto win = MarkerTree::parse("sys_platform == 'win32'");
    auto nt = MarkerTree::parse("os_name == 'nt'");
    auto linux_m = MarkerTree::parse("sys_platform == 'linux'");
    assert(win.is_disjoint(linux_m));
    assert(win.implies(nt));
    assert(!linux_m.implies(nt));

    auto py310 = MarkerTree::parse("python_version >= '3.10'");
    auto py38 = MarkerTree::parse("python_version >= '3.8'");
    assert(py310.implies(py38));
    assert(!py38.implies(py310));
    std::cout << "  PASS: marker_algebra_contradictions_and_tautologies\n";
}

void test_marker_parens_inverted_and_groups() {
    auto env = MarkerEnvironment::current();
    env.sys_platform = "linux";
    env.os_name = "posix";
    env.platform_system = "Linux";
    env.python_version = Version::parse("3.12");
    env.python_full_version = Version::parse("3.12.4");

    // Вложенные скобки и операторы без пробелов
    auto m = MarkerTree::parse("(sys_platform=='linux' or sys_platform=='darwin') and python_version>='3.10'");
    assert(m.evaluate(env, {}));
    env.sys_platform = "win32";
    assert(!m.evaluate(env, {}));

    // Инвертированные выражения: 'linux' in sys_platform, 'dev' in dependency_groups
    env.sys_platform = "linux";
    auto inv = MarkerTree::parse("'lin' in sys_platform and 'test' in dependency_groups");
    assert(inv.evaluate(env, {}, {"test"}));
    assert(!inv.evaluate(env, {}, {"docs"}));

    // Отрицание версионных маркеров (исправление старого бага)
    auto lt310 = MarkerTree::parse("python_version < '3.10'");
    assert(!lt310.evaluate(env, {}));
    assert(lt310.negate().evaluate(env, {}));
    std::cout << "  PASS: marker_parens_inverted_and_groups\n";
}

void test_marker_simplification_and_extras() {
    auto m = MarkerTree::parse("extra == 'dev' and python_version >= '3.10'");
    assert(m.top_level_extra_name() == "dev");
    auto simplified = m.simplify_extras({"dev"});
    assert(!simplified.top_level_extra_name().has_value());
    assert(m.simplify_not_extras({"dev"}).is_false());

    auto py_simp = m.simplify_python_versions(Version::parse("3.11"), std::nullopt);
    assert(py_simp.top_level_extra_name() == "dev");
    assert(py_simp.without_extras().is_true());
    std::cout << "  PASS: marker_simplification_and_extras\n";
}

void test_requirement_direct_url_and_markers() {
    auto r1 = Requirement::parse("requests[security,socks] >= 2.28, < 3.0 ; python_version >= '3.8'");
    assert(r1.name == "requests");
    assert(r1.extras.size() == 2);
    assert(r1.version_spec.has_value());
    assert(!r1.url.has_value());

    auto r2 = Requirement::parse("my-pkg[dev] @ https://example.com/my_pkg-1.0.0-py3-none-any.whl ; sys_platform == 'linux'");
    assert(r2.name == "my-pkg");
    assert(r2.url.has_value() && *r2.url == "https://example.com/my_pkg-1.0.0-py3-none-any.whl");
    assert(!r2.marker.is_true());
    std::cout << "  PASS: requirement_direct_url_and_markers\n";
}

} // namespace

int main() {
    std::cout << "=== PEP 508 & MarkerTree Algebra Test Suite ===\n";
    test_marker_algebra_contradictions_and_tautologies();
    test_marker_parens_inverted_and_groups();
    test_marker_simplification_and_extras();
    test_requirement_direct_url_and_markers();
    std::cout << "=== ALL PEP 508 MARKER TESTS PASSED ===\n";
    return 0;
}
