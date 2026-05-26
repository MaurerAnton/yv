#include "yv/scripts.hpp"
#include <iostream>
#include <cassert>
using namespace yv::scripts;

void test_parse_pep723() {
    std::string content = "# /// script\n# requires-python = \">=3.10\"\n# dependencies = [\"requests\", \"rich>=13.0\"]\n# ///\nimport requests\nprint(\"hello\")\n";
    auto meta = Pep723Script::parse(content);
    assert(meta.has_value()); assert(meta->is_pep723);
    assert(meta->python_version == ">=3.10");
    assert(meta->dependencies.size() == 2);
    assert(meta->dependencies[0] == "requests");
    std::cout << "  PASS: PEP 723 parse" << std::endl;
}
void test_is_pep723() {
    assert(Pep723Script::is_pep723("# /// script\n# ///\ncode"));
    assert(!Pep723Script::is_pep723("just regular python"));
    std::cout << "  PASS: PEP 723 detection" << std::endl;
}
void test_parse_non_pep723() {
    auto meta = Pep723Script::parse("print('hello')");
    assert(!meta.has_value());
    std::cout << "  PASS: non-PEP 723 returns nullopt" << std::endl;
}
int main() {
    std::cout << "=== Scripts Test Suite ===" << std::endl;
    test_parse_pep723(); test_is_pep723(); test_parse_non_pep723();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl; return 0;
}
