#include "yv/requirements.hpp"
#include <iostream>
#include <cassert>
#include <sstream>
using namespace yv::requirements;

void test_parse_simple() {
    auto e = RequirementsEntry::parse("numpy");
    assert(e.has_value());
    assert(e->name == "numpy");
    assert(!e->version_spec.has_value());
    std::cout << "  PASS: parse 'numpy'" << std::endl;
}

void test_parse_with_version() {
    auto e = RequirementsEntry::parse("numpy>=1.20,<2.0");
    assert(e.has_value());
    assert(e->name == "numpy");
    assert(e->version_spec.has_value());
    std::cout << "  PASS: parse 'numpy>=1.20,<2.0'" << std::endl;
}

void test_parse_with_marker() {
    auto e = RequirementsEntry::parse("numpy>=1.20; python_version>='3.8'");
    assert(e.has_value());
    assert(e->name == "numpy");
    assert(e->marker.has_value());
    std::cout << "  PASS: parse with marker" << std::endl;
}

void test_parse_with_extras() {
    auto e = RequirementsEntry::parse("requests[security]>=2.28");
    assert(e.has_value());
    assert(e->name == "requests");
    assert(!e->extras.empty());
    assert(e->extras[0] == "security");
    std::cout << "  PASS: parse with extras" << std::endl;
}

void test_parse_editable() {
    auto e = RequirementsEntry::parse("-e /path/to/package");
    assert(e.has_value());
    assert(e->editable);
    std::cout << "  PASS: parse editable" << std::endl;
}

void test_parse_comment() {
    auto e = RequirementsEntry::parse("numpy==1.26.0  # trailing comment");
    assert(e.has_value());
    assert(e->name == "numpy");
    std::cout << "  PASS: parse with comment" << std::endl;
}

void test_parse_empty() {
    auto e = RequirementsEntry::parse("");
    assert(!e.has_value());
    auto e2 = RequirementsEntry::parse("# comment only");
    assert(!e2.has_value());
    std::cout << "  PASS: parse empty/comment" << std::endl;
}

void test_parse_url() {
    auto e = RequirementsEntry::parse("https://github.com/user/repo.git@v1.0");
    assert(e.has_value());
    assert(e->url.has_value());
    std::cout << "  PASS: parse URL" << std::endl;
}

void test_spec_parse_txt() {
    std::string content = "numpy>=1.20\\nscipy\\n-c constraints.txt\\nmatplotlib>=3.5";
    auto spec = RequirementsSpecification::from_requirements_txt(content);
    assert(!spec.requirements.empty());
    std::cout << "  PASS: parse requirements.txt" << std::endl;
}

int main() {
    std::cout << "=== Requirements Test Suite ===" << std::endl;
    test_parse_simple();
    test_parse_with_version();
    test_parse_with_marker();
    test_parse_with_extras();
    test_parse_editable();
    test_parse_comment();
    test_parse_empty();
    test_parse_url();
    test_spec_parse_txt();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
