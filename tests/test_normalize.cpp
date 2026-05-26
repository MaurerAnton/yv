#include "yv/normalize.hpp"
#include <iostream>
#include <cassert>
#include <string>
using namespace yv;
void test_normalize_simple() {
    assert(PackageName::normalize("NumPy") == "numpy");
    assert(PackageName::normalize("Requests") == "requests");
    std::cout << "  PASS: simple normalization" << std::endl;
}
void test_normalize_underscores() {
    assert(PackageName::normalize("my_package") == "my-package");
    assert(PackageName::normalize("some.module") == "some-module");
    std::cout << "  PASS: underscore/dot normalization" << std::endl;
}
void test_normalize_collapse() {
    assert(PackageName::normalize("foo__bar") == "foo-bar");
    assert(PackageName::normalize("a..b") == "a-b");
    std::cout << "  PASS: collapse separators" << std::endl;
}
void test_package_name_ctor() {
    PackageName pn("NumPy");
    assert(pn.raw() == "NumPy");
    assert(pn.normalized() == "numpy");
    std::cout << "  PASS: PackageName constructor" << std::endl;
}
void test_package_name_compare() {
    PackageName a("numpy"), b("NumPy");
    assert(a == b);  // Compare by normalized form
    PackageName c("scipy");
    assert(a != c);
    std::cout << "  PASS: PackageName comparison" << std::endl;
}
void test_package_name_hash() {
    PackageName::Hash h;
    assert(h(PackageName("numpy")) == h(PackageName("NumPy")));
    std::cout << "  PASS: PackageName hashing" << std::endl;
}
int main() {
    std::cout << "=== Normalize Test Suite ===" << std::endl;
    test_normalize_simple(); test_normalize_underscores(); test_normalize_collapse();
    test_package_name_ctor(); test_package_name_compare(); test_package_name_hash();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl; return 0;
}
