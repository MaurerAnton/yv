#include "yv/python.hpp"
#include <iostream>
#include <cassert>
#include <string>
using namespace yv::python;

void test_version_parse() {
    auto v = PythonVersion::parse("3.12.1");
    assert(std::holds_alternative<PythonVersion>(v));
    const auto& pv = std::get<PythonVersion>(v);
    assert(pv.major() == 3); assert(pv.minor() == 12); assert(pv.patch().value_or(0) == 1);
    std::cout << "  PASS: parse 3.12.1" << std::endl;
}
void test_version_parse_short() {
    auto v = PythonVersion::parse("3.10");
    assert(std::holds_alternative<PythonVersion>(v));
    const auto& pv = std::get<PythonVersion>(v);
    assert(pv.major() == 3); assert(pv.minor() == 10); assert(pv.patch().value_or(0) == 0);
    std::cout << "  PASS: parse 3.10" << std::endl;
}
void test_version_parse_pre() {
    auto v = PythonVersion::parse("3.13.0a5");
    assert(std::holds_alternative<PythonVersion>(v));
    const auto& pv = std::get<PythonVersion>(v);
    assert(pv.major() == 3); assert(pv.pre().has_value());
    std::cout << "  PASS: parse 3.13.0a5" << std::endl;
}
void test_version_to_string() {
    auto v = PythonVersion::parse("3.12.1");
    assert(std::holds_alternative<PythonVersion>(v));
    assert(std::get<PythonVersion>(v).to_string() == "3.12.1");
    std::cout << "  PASS: to_string" << std::endl;
}
void test_version_compare() {
    auto a = std::get<PythonVersion>(PythonVersion::parse("3.10"));
    auto b = std::get<PythonVersion>(PythonVersion::parse("3.12"));
    assert(a < b); assert(!(a == b));
    std::cout << "  PASS: compare" << std::endl;
}
void test_request_match() {
    auto req = std::get<VersionRequest>(VersionRequest::parse("3.12"));
    assert(req.matches_version(std::get<PythonVersion>(PythonVersion::parse("3.12.0"))));
    assert(req.matches_version(std::get<PythonVersion>(PythonVersion::parse("3.12.5"))));
    assert(!req.matches_version(std::get<PythonVersion>(PythonVersion::parse("3.11.0"))));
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
