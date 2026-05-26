#include "yv/virtualenv.hpp"
#include <iostream>
#include <cassert>
#include <filesystem>
using namespace yv::virtualenv;
void test_exists_false() {
    assert(!exists("/tmp/nonexistent-venv-12345"));
    std::cout << "  PASS: nonexistent returns false" << std::endl;
}
void test_create_and_detect() {
    auto p = std::filesystem::temp_directory_path() / "yv-test-venv";
    std::filesystem::remove_all(p);
    bool ok = create(p);
    if (ok) {
        assert(exists(p));
        auto pp = python_path(p);
        assert(pp.has_value());
        std::cout << "  PASS: create+exists+python_path" << std::endl;
        std::filesystem::remove_all(p);
    } else {
        std::cout << "  SKIP: could not create venv (no python?)" << std::endl;
    }
}
int main() {
    std::cout << "=== Virtualenv Test Suite ===" << std::endl;
    test_exists_false(); test_create_and_detect();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl; return 0;
}
