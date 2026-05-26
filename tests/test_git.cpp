#include "yv/git_types.hpp"
#include "yv/git.hpp"
#include <iostream>
#include <cassert>
#include <string>
using namespace yv::git;
void test_parse_git_url_simple() {
    auto u = parse_git_url("https://github.com/user/repo.git");
    assert(u.repository == "https://github.com/user/repo.git");
    assert(!u.reference.has_value());
    std::cout << "  PASS: simple git URL" << std::endl;
}
void test_parse_git_url_with_ref() {
    auto u = parse_git_url("https://github.com/user/repo.git@v1.0");
    assert(u.repository == "https://github.com/user/repo.git");
    assert(u.reference.value_or("") == "v1.0");
    std::cout << "  PASS: git URL with reference" << std::endl;
}
void test_git_plus_prefix() {
    auto u = parse_git_url("git+https://github.com/user/repo.git");
    assert(u.repository == "https://github.com/user/repo.git");
    std::cout << "  PASS: git+ prefix stripped" << std::endl;
}
void test_to_string() {
    GitUrl u{"https://github.com/user/repo.git", std::string("v2.0"), std::nullopt};
    auto s = to_string(u);
    assert(s.find("v2.0") != std::string::npos);
    std::cout << "  PASS: to_string with ref" << std::endl;
}
int main() {
    std::cout << "=== Git Test Suite ===" << std::endl;
    test_parse_git_url_simple(); test_parse_git_url_with_ref();
    test_git_plus_prefix(); test_to_string();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl; return 0;
}
