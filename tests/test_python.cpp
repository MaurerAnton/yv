#include "yv/python.hpp"
#include <iostream>
#include <cassert>
#include <string>
using namespace yv::python;

void test_version_parse() {
    auto v = PythonVersion::parse("3.12.1");
    assert(v.has_value()); assert(v->major==3); assert(v->minor==12); assert(v->patch==1);
    std::cout << "  PASS: parse 3.12.1" << std::endl;
}
void test_version_parse_short() {
    auto v = PythonVersion::parse("3.10");
    assert(v.has_value()); assert(v->major==3); assert(v->minor==10); assert(v->patch==0);
    std::cout << "  PASS: parse 3.10" << std::endl;
}
void test_version_parse_pre() {
    auto v = PythonVersion::parse("3.13.0a5");
    assert(v.has_value()); assert(v->major==3); assert(!v->prerelease.empty());
    std::cout << "  PASS: parse 3.13.0a5" << std::endl;
}
void test_version_to_string() {
    auto v = PythonVersion::parse("3.12.1"); assert(v->to_string()=="3.12.1");
    std::cout << "  PASS: to_string" << std::endl;
}
void test_version_compare() {
    auto a=PythonVersion::parse("3.10"), b=PythonVersion::parse("3.12");
    assert(a<b); assert(!(a==b));
    std::cout << "  PASS: compare" << std::endl;
}
void test_request_match() {
    PythonRequest req; req.version_spec="3.12";
    assert(req.matches(*PythonVersion::parse("3.12.0")));
    assert(req.matches(*PythonVersion::parse("3.12.5")));
    assert(!req.matches(*PythonVersion::parse("3.11.0")));
    std::cout << "  PASS: request match" << std::endl;
}
void test_interpreter_from_system() {
    auto info = InterpreterInfo::from_system();
    if (info) std::cout << "  System Python: " << info->to_string() << std::endl;
    else std::cout << "  No system Python found" << std::endl;
}
void test_manager_install_root() {
    auto root = PythonManager::install_root();
    assert(!root.string().empty());
    std::cout << "  PASS: install root: " << root << std::endl;
}
int main() {
    std::cout << "=== Python Test Suite ===" << std::endl;
    test_version_parse(); test_version_parse_short(); test_version_parse_pre();
    test_version_to_string(); test_version_compare(); test_request_match();
    test_interpreter_from_system(); test_manager_install_root();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl; return 0;
}
