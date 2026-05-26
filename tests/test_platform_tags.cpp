#include "yv/platform_tags.hpp"
#include <iostream>
#include <cassert>
#include <string>
#include <algorithm>
using namespace yv;

void test_current_tags_not_empty() {
    auto tags = PlatformTags::current();
    assert(!tags.empty());
    assert(tags.size() > 3);
    std::cout << "  PASS: current tags have " << tags.size() << " entries" << std::endl;
}

void test_universal_tag() {
    assert(PlatformTags::is_universal("py3-none-any"));
    assert(PlatformTags::is_universal("py2.py3-none-any"));
    assert(!PlatformTags::is_universal("cp310-cp310-manylinux_x86_64"));
    std::cout << "  PASS: universal tag detection" << std::endl;
}

void test_compatible_wheel() {
    auto tags = PlatformTags::current();
    assert(PlatformTags::compatible("numpy-1.26.0-py3-none-any.whl", tags));
    assert(PlatformTags::compatible("scipy-1.11.0-py3-none-manylinux_x86_64.whl", tags));
    assert(!PlatformTags::compatible("pkg-1.0-cp310-cp310-win_amd64.whl", {"linux_x86_64"}));
    std::cout << "  PASS: wheel compatibility" << std::endl;
}

void test_parse_wheel_tags() {
    auto tags = PlatformTags::from_filename("pkg-1.0.0-cp310-cp310-manylinux_x86_64.whl");
    assert(tags.size() == 3);
    assert(tags[0] == "cp310");
    assert(tags[1] == "cp310");
    assert(tags[2] == "manylinux_x86_64");
    std::cout << "  PASS: parse wheel tags" << std::endl;
}

void test_python_tag() { assert(PlatformTags::python_tag() == "py3"); std::cout << "  PASS: python tag" << std::endl; }
void test_abi_tag() { assert(PlatformTags::abi_tag() == "none"); std::cout << "  PASS: abi tag" << std::endl; }

void test_manylinux_tags() {
    auto tags = PlatformTags::manylinux_tags();
    assert(!tags.empty());
    assert(std::find(tags.begin(), tags.end(), "manylinux_2_17_x86_64") != tags.end());
    std::cout << "  PASS: manylinux tags" << std::endl;
}

void test_macos_tags() {
    auto tags = PlatformTags::macos_tags();
    assert(!tags.empty());
    std::cout << "  PASS: macOS tags" << std::endl;
}

void test_windows_tags() {
    auto tags = PlatformTags::windows_tags();
    assert(!tags.empty());
    std::cout << "  PASS: Windows tags" << std::endl;
}

int main() {
    std::cout << "=== Platform Tags Test Suite ===" << std::endl;
    test_current_tags_not_empty();
    test_universal_tag();
    test_compatible_wheel();
    test_parse_wheel_tags();
    test_python_tag();
    test_abi_tag();
    test_manylinux_tags();
    test_macos_tags();
    test_windows_tags();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
