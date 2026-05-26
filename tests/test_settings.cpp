#include "yv/settings.hpp"
#include <iostream>
#include <cassert>
using namespace yv::settings;

void test_defaults() {
    auto s = ConfigSettings::defaults();
    assert(!s.index_url.empty());
    assert(s.index_url[0] == "https://pypi.org/simple/");
    assert(s.concurrency.downloads == 50);
    assert(s.concurrency.builds == 4);
    assert(s.concurrency.installs == 8);
    assert(s.link_mode == LinkMode::Symlink);
    assert(s.preview == PreviewMode::Disabled);
    assert(!s.no_build_isolation);
    std::cout << "  PASS: default config" << std::endl;
}

void test_modify() {
    auto s = ConfigSettings::defaults();
    s.no_cache = true;
    s.offline = true;
    s.reinstall = true;
    s.link_mode = LinkMode::Copy;
    assert(s.no_cache);
    assert(s.offline);
    assert(s.reinstall);
    assert(s.link_mode == LinkMode::Copy);
    std::cout << "  PASS: modify config" << std::endl;
}

int main() {
    std::cout << "=== Settings Test Suite ===" << std::endl;
    test_defaults();
    test_modify();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
