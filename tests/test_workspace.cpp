#include "yv/workspace.hpp"
#include <iostream>
#include <cassert>
#include <filesystem>
#include <fstream>
using namespace yv::workspace;

void test_config_parse_name() {
    std::string toml = R"([project]
name = "my-package"
version = "1.0.0"
requires-python = ">=3.10"
dependencies = ["numpy>=1.20", "scipy"]
)";
    auto cfg = ProjectConfig::from_toml(toml);
    assert(cfg.name() == "my-package");
    assert(cfg.version() == "1.0.0");
    assert(cfg.python_requires() == ">=3.10");
    std::cout << "  PASS: config parse name/version" << std::endl;
}

void test_config_parse_build_backend() {
    std::string toml = R"([build-system]
requires = ["hatchling"]
build-backend = "hatchling.build"
[project]
name = "test"
version = "0.1.0"
)";
    auto cfg = ProjectConfig::from_toml(toml);
    assert(cfg.build_backend() == "hatchling.build");
    std::cout << "  PASS: config build backend" << std::endl;
}

void test_config_empty() {
    auto cfg = ProjectConfig::from_toml("");
    assert(cfg.name().empty());
    std::cout << "  PASS: config empty" << std::endl;
}

void test_workspace_find_root() {
    // Create a temporary workspace structure
    auto tmp = std::filesystem::temp_directory_path() / "yv-test-ws";
    std::filesystem::create_directories(tmp / "packages" / "pkg1");
    std::ofstream(tmp / "pyproject.toml") << "[tool.yv.workspace]\nmembers = [\"packages/*\"]\n[project]\nname = \"root\"\n";
    std::ofstream(tmp / "packages" / "pkg1" / "pyproject.toml") << "[project]\nname = \"pkg1\"\nversion = \"0.1.0\"\n";
    
    auto root = Workspace::find_root(tmp / "packages" / "pkg1");
    assert(root.has_value());
    assert(*root == std::filesystem::canonical(tmp));
    
    std::filesystem::remove_all(tmp);
    std::cout << "  PASS: workspace find root" << std::endl;
}

void test_workspace_member_config() {
    WorkspaceMember m;
    m.name = "my-lib";
    m.root = "libs/my-lib";
    m.dependencies = {"numpy", "scipy"};
    m.dev_dependencies = {"pytest"};
    assert(m.name == "my-lib");
    assert(m.dependencies.size() == 2);
    assert(m.dev_dependencies.size() == 1);
    std::cout << "  PASS: workspace member" << std::endl;
}

int main() {
    std::cout << "=== Workspace Test Suite ===" << std::endl;
    test_config_parse_name();
    test_config_parse_build_backend();
    test_config_empty();
    test_workspace_find_root();
    test_workspace_member_config();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
