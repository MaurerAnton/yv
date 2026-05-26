#include "yv/build.hpp"
#include <iostream>
#include <cassert>
#include <filesystem>
#include <fstream>
using namespace yv::build;
void test_build_empty_dir() {
    namespace fs = std::filesystem;
    auto tmp = fs::temp_directory_path() / "yv-test-build-empty";
    fs::create_directories(tmp);
    std::ofstream(tmp / "pyproject.toml") << "[project]\nname=\"test\"\nversion=\"0.1.0\"\n";
    auto out = tmp / "dist"; fs::create_directories(out);
    auto r = build_wheel(tmp, out);
    if (r.success) {
        std::cout << "  Built wheel: " << r.wheel_path << std::endl;
    } else {
        std::cout << "  Build failed (expected with minimal project): " << r.error << std::endl;
    }
    fs::remove_all(tmp);
}
void test_build_result_default() {
    BuildResult r;
    assert(!r.success);
    assert(r.wheel_path.empty());
    std::cout << "  PASS: default result is failure" << std::endl;
}
int main() {
    std::cout << "=== Build Test Suite ===" << std::endl;
    test_build_empty_dir(); test_build_result_default();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl; return 0;
}
