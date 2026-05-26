#include "yv/pep508.hpp"
#include <iostream>
#include <cassert>
#include <string>

using namespace yv;

// ================================================================
// Marker expression tests
// ================================================================
void test_marker_python_version() {
    auto tree = MarkerTree::parse("python_version >= '3.8'");
    MarkerEnvironment env;
    env.python_version = Version::parse("3.10");
    std::vector<std::string> extras;
    assert(tree.evaluate(env, extras));
    std::cout << "  PASS: python_version >= '3.8' with 3.10" << std::endl;
}

void test_marker_python_version_fail() {
    auto tree = MarkerTree::parse("python_version >= '3.12'");
    MarkerEnvironment env;
    env.python_version = Version::parse("3.10");
    std::vector<std::string> extras;
    assert(!tree.evaluate(env, extras));
    std::cout << "  PASS: python_version >= '3.12' with 3.10 (fail)" << std::endl;
}

void test_marker_sys_platform() {
    auto tree = MarkerTree::parse("sys_platform == 'linux'");
    MarkerEnvironment env;
    env.sys_platform = "linux";
    std::vector<std::string> extras;
    assert(tree.evaluate(env, extras));
    std::cout << "  PASS: sys_platform == 'linux'" << std::endl;
}

void test_marker_os_name() {
    auto tree = MarkerTree::parse("os_name == 'posix'");
    MarkerEnvironment env;
    env.os_name = "posix";
    std::vector<std::string> extras;
    assert(tree.evaluate(env, extras));
    std::cout << "  PASS: os_name == 'posix'" << std::endl;
}

void test_marker_extra() {
    auto tree = MarkerTree::parse("extra == 'security'");
    MarkerEnvironment env;
    std::vector<std::string> extras = {"security"};
    assert(tree.evaluate(env, extras));
    std::cout << "  PASS: extra == 'security'" << std::endl;
}

void test_marker_extra_not_present() {
    auto tree = MarkerTree::parse("extra == 'security'");
    MarkerEnvironment env;
    std::vector<std::string> extras = {"testing"};
    assert(!tree.evaluate(env, extras));
    std::cout << "  PASS: extra == 'security' with other extras (fail)" << std::endl;
}

void test_marker_and() {
    auto tree = MarkerTree::parse("python_version >= '3.8' and sys_platform == 'linux'");
    MarkerEnvironment env;
    env.python_version = Version::parse("3.10");
    env.sys_platform = "linux";
    std::vector<std::string> extras;
    assert(tree.evaluate(env, extras));
    std::cout << "  PASS: AND marker both true" << std::endl;
}

void test_marker_and_fail() {
    auto tree = MarkerTree::parse("python_version >= '3.8' and sys_platform == 'win32'");
    MarkerEnvironment env;
    env.python_version = Version::parse("3.10");
    env.sys_platform = "linux";
    std::vector<std::string> extras;
    assert(!tree.evaluate(env, extras));
    std::cout << "  PASS: AND marker one false" << std::endl;
}

void test_marker_or() {
    auto tree = MarkerTree::parse("python_version >= '3.12' or sys_platform == 'linux'");
    MarkerEnvironment env;
    env.python_version = Version::parse("3.10");
    env.sys_platform = "linux";
    std::vector<std::string> extras;
    assert(tree.evaluate(env, extras));  // second clause true
    std::cout << "  PASS: OR marker second true" << std::endl;
}

void test_marker_implementation_name() {
    auto tree = MarkerTree::parse("implementation_name == 'cpython'");
    MarkerEnvironment env;
    env.implementation_name = "cpython";
    std::vector<std::string> extras;
    assert(tree.evaluate(env, extras));
    std::cout << "  PASS: implementation_name == 'cpython'" << std::endl;
}

void test_marker_platform_machine() {
    auto tree = MarkerTree::parse("platform_machine == 'x86_64'");
    MarkerEnvironment env;
    env.platform_machine = "x86_64";
    std::vector<std::string> extras;
    assert(tree.evaluate(env, extras));
    std::cout << "  PASS: platform_machine == 'x86_64'" << std::endl;
}

// ================================================================
// Requirement parsing tests
// ================================================================
void test_requirement_simple() {
    auto req = Requirement::parse("numpy");
    assert(req.name == "numpy");
    assert(!req.version_spec.has_value());
    std::cout << "  PASS: requirement 'numpy'" << std::endl;
}

void test_requirement_with_version() {
    auto req = Requirement::parse("numpy>=1.20,<2.0");
    assert(req.name == "numpy");
    assert(req.version_spec.has_value());
    std::cout << "  PASS: requirement 'numpy>=1.20,<2.0'" << std::endl;
}

void test_requirement_with_marker() {
    auto req = Requirement::parse("numpy>=1.20; python_version>='3.8'");
    assert(req.name == "numpy");
    assert(req.version_spec.has_value());
    assert(!req.marker.is_true());
    std::cout << "  PASS: requirement with marker" << std::endl;
}

void test_requirement_with_extras() {
    auto req = Requirement::parse("requests[security]>=2.28");
    assert(req.name == "requests");
    assert(!req.extras.empty());
    assert(req.extras[0] == "security");
    std::cout << "  PASS: requirement with extras" << std::endl;
}

void test_requirement_with_multiple_extras() {
    auto req = Requirement::parse("psycopg[binary,pool]");
    assert(req.name == "psycopg");
    assert(req.extras.size() >= 2);
    std::cout << "  PASS: requirement with multiple extras" << std::endl;
}

void test_requirement_to_string() {
    auto req = Requirement::parse("requests[security]>=2.28,<3; python_version>='3.8'");
    auto s = req.to_string();
    assert(!s.empty());
    std::cout << "  PASS: requirement to_string: " << s << std::endl;
}

// ================================================================
// MarkerOperator tests
// ================================================================
void test_operator_parse() {
    assert(parse_marker_operator("==").has_value());
    assert(parse_marker_operator("!=").has_value());
    assert(parse_marker_operator(">=").has_value());
    assert(parse_marker_operator("<=").has_value());
    assert(parse_marker_operator(">").has_value());
    assert(parse_marker_operator("<").has_value());
    assert(parse_marker_operator("~=").has_value());
    assert(parse_marker_operator("in").has_value());
    std::cout << "  PASS: operator parsing" << std::endl;
}

void test_operator_negate() {
    auto eq = negate_marker_operator(MarkerOperator::Equal);
    assert(eq.has_value() && *eq == MarkerOperator::NotEqual);
    auto gt = negate_marker_operator(MarkerOperator::GreaterThan);
    assert(gt.has_value() && *gt == MarkerOperator::LessEqual);
    std::cout << "  PASS: operator negation" << std::endl;
}

// ================================================================
// MarkerEnvironment tests
// ================================================================
void test_env_builder() {
    MarkerEnvironmentBuilder builder;
    builder.implementation_name = "cpython";
    builder.python_version = "3.11";
    builder.python_full_version = "3.11.4";
    builder.sys_platform = "linux";
    builder.os_name = "posix";
    builder.platform_machine = "x86_64";

    auto env = builder.build();
    assert(env.has_value());
    assert(env->implementation_name == "cpython");
    assert(env->os_name == "posix");
    assert(env->sys_platform == "linux");
    std::cout << "  PASS: environment builder" << std::endl;
}

// ================================================================
// MarkerTree simplification tests
// ================================================================
void test_marker_always_true() {
    auto tree = MarkerTree::always_true();
    MarkerEnvironment env;
    std::vector<std::string> extras;
    assert(tree.evaluate(env, extras));
    std::cout << "  PASS: always_true" << std::endl;
}

void test_marker_always_false() {
    auto tree = MarkerTree::always_false();
    MarkerEnvironment env;
    std::vector<std::string> extras;
    assert(!tree.evaluate(env, extras));
    std::cout << "  PASS: always_false" << std::endl;
}

void test_marker_negate() {
    auto tree = MarkerTree::parse("python_version >= '3.8'");
    auto negated = tree.negate();
    MarkerEnvironment env;
    env.python_version = Version::parse("3.7");
    std::vector<std::string> extras;
    assert(negated.evaluate(env, extras));
    std::cout << "  PASS: marker negation" << std::endl;
}

// ================================================================
int main() {
    std::cout << "=== PEP 508 Test Suite ===" << std::endl;
    std::cout << std::endl;

    std::cout << "--- Markers ---" << std::endl;
    test_marker_python_version();
    test_marker_python_version_fail();
    test_marker_sys_platform();
    test_marker_os_name();
    test_marker_extra();
    test_marker_extra_not_present();
    test_marker_and();
    test_marker_and_fail();
    test_marker_or();
    test_marker_implementation_name();
    test_marker_platform_machine();

    std::cout << "\n--- Requirements ---" << std::endl;
    test_requirement_simple();
    test_requirement_with_version();
    test_requirement_with_marker();
    test_requirement_with_extras();
    test_requirement_with_multiple_extras();
    test_requirement_to_string();

    std::cout << "\n--- Operators ---" << std::endl;
    test_operator_parse();
    test_operator_negate();

    std::cout << "\n--- Environment ---" << std::endl;
    test_env_builder();

    std::cout << "\n--- Simplification ---" << std::endl;
    test_marker_always_true();
    test_marker_always_false();
    test_marker_negate();

    std::cout << "\n=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
