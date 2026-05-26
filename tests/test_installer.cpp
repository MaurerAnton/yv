#include "yv/installer.hpp"
#include "yv/install_wheel.hpp"
#include <iostream>
#include <cassert>
#include <string>
#include <vector>
#include <filesystem>
using namespace yv::installer;
namespace fs = std::filesystem;

void test_site_packages_empty() {
    SitePackages sp("/nonexistent/path");
    assert(sp.size() == 0);
    assert(!sp.has_package("numpy"));
    assert(!sp.get_version("numpy").has_value());
    std::cout << "  PASS: empty site packages" << std::endl;
}

void test_site_packages_add() {
    SitePackages sp("/tmp/test");
    sp.add_package("numpy", "1.26.0", "/tmp/test/numpy-1.26.0.dist-info");
    assert(sp.has_package("numpy"));
    assert(sp.get_version("numpy").value_or("") == "1.26.0");
    assert(sp.size() == 1);
    std::cout << "  PASS: site packages add" << std::endl;
}

void test_site_packages_remove() {
    SitePackages sp("/tmp/test");
    sp.add_package("scipy", "1.11.0", "/tmp/scipy.dist-info");
    sp.remove_package("scipy");
    assert(!sp.has_package("scipy"));
    std::cout << "  PASS: site packages remove" << std::endl;
}

void test_planner_install() {
    SitePackages sp("/tmp/test");
    std::vector<std::string> reqs = {"numpy>=1.20", "scipy"};
    auto plan = Planner::plan(sp, reqs);
    assert(!plan.to_install.empty());
    bool has_numpy = false, has_scipy = false;
    for (auto& p : plan.to_install) {
        if (p.find("numpy") != std::string::npos) has_numpy = true;
        if (p.find("scipy") != std::string::npos) has_scipy = true;
    }
    assert(has_numpy && has_scipy);
    std::cout << "  PASS: planner install (" << plan.to_install.size() << " packages)" << std::endl;
}

void test_planner_uninstall() {
    SitePackages sp("/tmp/test");
    sp.add_package("old-pkg", "0.1.0", "/tmp/old.dist-info");
    std::vector<std::string> reqs = {"numpy"};
    auto plan = Planner::plan(sp, reqs);
    bool has_old = false;
    for (auto& p : plan.to_uninstall) {
        if (p == "old-pkg") has_old = true;
    }
    assert(has_old);
    std::cout << "  PASS: planner uninstall" << std::endl;
}

void test_satisfies() {
    SitePackages sp("/tmp/test");
    sp.add_package("numpy", "1.26.0", "/tmp/numpy.dist-info");
    std::vector<std::string> reqs = {"numpy"};
    auto result = sp.satisfies(reqs, {});
    assert(result.satisfied);
    assert(result.missing.empty());
    std::cout << "  PASS: satisfies check" << std::endl;
}

void test_satisfies_missing() {
    SitePackages sp("/tmp/test");
    std::vector<std::string> reqs = {"nonexistent-pkg"};
    auto result = sp.satisfies(reqs, {});
    assert(!result.satisfied);
    assert(!result.missing.empty());
    std::cout << "  PASS: satisfies missing" << std::endl;
}

void test_wheel_install() {
    // Test wheel filename parsing
    auto wn = yv::install::WheelName::parse("pip-26.1.1-py3-none-any.whl");
    assert(wn.has_value());
    assert(wn->distribution == "pip");
    assert(wn->version == "26.1.1");
    assert(wn->python_tag == "py3");
    assert(wn->platform_tag == "any");
    std::cout << "  PASS: wheel name parse" << std::endl;

    // Test wheel installation
    std::string wheel = "/usr/lib/python3.14/ensurepip/_bundled/pip-26.1.1-py3-none-any.whl";
    if (!fs::exists(wheel)) {
        wheel = "/usr/lib/python3.12/ensurepip/_bundled/pip-25.0.1-py3-none-any.whl";
    }
    if (fs::exists(wheel)) {
        std::string target = "/tmp/test_yv_wheel_install/sp";
        fs::remove_all(target);
        fs::create_directories(target);

        yv::install::WheelInstaller installer;
        bool ok = installer.install(wheel, target, false, false);
        assert(ok);

        int count = 0;
        for (const auto& e : fs::recursive_directory_iterator(target)) {
            if (!e.is_directory()) ++count;
        }
        assert(count >= 5);

        bool has_dist_info = false;
        for (const auto& e : fs::directory_iterator(target)) {
            if (e.path().filename().string().find(".dist-info") != std::string::npos)
                has_dist_info = true;
        }
        assert(has_dist_info);
        std::cout << "  PASS: wheel install (" << count << " files)" << std::endl;
    } else {
        std::cout << "  SKIP: no test wheel available" << std::endl;
    }
}

int main() {
    std::cout << "=== Installer Test Suite ===" << std::endl;
    test_site_packages_empty();
    test_site_packages_add();
    test_site_packages_remove();
    test_planner_install();
    test_planner_uninstall();
    test_satisfies();
    test_satisfies_missing();
    test_wheel_install();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
