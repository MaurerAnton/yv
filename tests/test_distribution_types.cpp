#include "yv/distribution_types.hpp"
#include "yv/pep440.hpp"
#include <iostream>
#include <cassert>
#include <string>
#include <chrono>

using namespace yv;
using namespace yv::dist;

void test_file_creation() {
    File f("numpy-1.26.0-cp310-cp310-manylinux_x86_64.whl", 12345678, "abc123def456");
    assert(f.filename() == "numpy-1.26.0-cp310-cp310-manylinux_x86_64.whl");
    assert(f.size() == 12345678);
    assert(f.sha256() == "abc123def456");
    assert(f.to_string().find("numpy") != std::string::npos);
    std::cout << "  PASS: file creation" << std::endl;
}

void test_index_url_pypi() {
    auto idx = IndexUrl::pypi();
    assert(idx.url() == "https://pypi.org/simple/");
    assert(!idx.is_file());
    assert(idx.is_default_pypi());
    std::cout << "  PASS: PyPI index URL" << std::endl;
}

void test_index_url_parse() {
    auto idx = IndexUrl::parse("https://example.com/simple/");
    assert(idx.url() == "https://example.com/simple/");
    assert(idx.scheme() == IndexUrl::Scheme::Https);
    std::cout << "  PASS: index URL parse" << std::endl;
}

void test_source_dist_extension() {
    assert(source_dist_extension_str(SourceDistExtension::TarGz) == ".tar.gz");
    assert(source_dist_extension_str(SourceDistExtension::Zip) == ".zip");
    assert(source_dist_extension_str(SourceDistExtension::TarXz) == ".tar.xz");
    assert(source_dist_extension_str(SourceDistExtension::Tar) == ".tar");
    std::cout << "  PASS: source dist extensions" << std::endl;
}

void test_registry_built_wheel() {
    RegistryBuiltWheel wheel;
    wheel.filename = "requests-2.28.0-py3-none-any.whl";
    wheel.file = std::make_shared<File>(wheel.filename, 102400, "hash123");
    wheel.index = IndexUrl::pypi();
    auto s = wheel.to_string();
    assert(s.find("requests") != std::string::npos);
    std::cout << "  PASS: registry built wheel" << std::endl;
}

void test_built_dist_registry() {
    std::vector<RegistryBuiltWheel> wheels;
    RegistryBuiltWheel w;
    w.filename = "test-1.0.0-py3-none-any.whl";
    wheels.push_back(w);
    auto bd = BuiltDist::registry(std::move(wheels));
    assert(bd.is_registry());
    assert(!bd.is_direct_url());
    assert(!bd.is_path());
    std::cout << "  PASS: built dist registry" << std::endl;
}

void test_built_dist_direct_url() {
    auto bd = BuiltDist::direct_url("package.whl", "https://example.com/package.whl", "/tmp/package.whl");
    assert(bd.is_direct_url());
    assert(bd.as_direct_url().filename == "package.whl");
    std::cout << "  PASS: built dist direct URL" << std::endl;
}

void test_built_dist_path() {
    auto bd = BuiltDist::path("local.whl", "/path/to/local.whl", "file:///path/to/local.whl");
    assert(bd.is_path());
    assert(bd.as_path().install_path == "/path/to/local.whl");
    std::cout << "  PASS: built dist path" << std::endl;
}

void test_package_id() {
    PackageId id("numpy", "1.26.0");
    assert(id.name() == "numpy");
    assert(id.version() == "1.26.0");
    assert(id.to_string() == "numpy-1.26.0");
    std::cout << "  PASS: package ID" << std::endl;
}

void test_package_id_equality() {
    PackageId a("numpy", "1.26.0");
    PackageId b("numpy", "1.26.0");
    PackageId c("scipy", "1.11.0");
    assert(a == b);
    assert(a != c);
    std::cout << "  PASS: package ID equality" << std::endl;
}

void test_resolution() {
    Resolution res;
    assert(res.size() == 0);
    res.add_package(PackageId("numpy", "1.26.0"), Dist());
    assert(res.size() == 1);
    assert(res.contains(PackageId("numpy", "1.26.0")));
    assert(!res.contains(PackageId("scipy", "1.11.0")));
    std::cout << "  PASS: resolution" << std::endl;
}

void test_requires_python() {
    RequiresPython rp(">=3.8");
    assert(rp.spec() == ">=3.8");
    assert(rp.is_satisfied_by("3.10"));
    assert(!rp.is_satisfied_by("3.7"));
    std::cout << "  PASS: requires python" << std::endl;
}

void test_origin_enum() {
    assert(origin_str(Origin::Registry) == "registry");
    assert(origin_str(Origin::DirectUrl) == "direct-url");
    assert(origin_str(Origin::Local) == "local");
    assert(origin_str(Origin::Git) == "git");
    assert(origin_str(Origin::Workspace) == "workspace");
    std::cout << "  PASS: origin enum" << std::endl;
}

void test_hash_policy() {
    assert(hash_policy_str(HashPolicy::None) == "none");
    assert(hash_policy_str(HashPolicy::Generate) == "generate");
    assert(hash_policy_str(HashPolicy::Require) == "require");
    assert(hash_policy_str(HashPolicy::Verify) == "verify");
    std::cout << "  PASS: hash policy" << std::endl;
}

void test_exclude_newer() {
    ExcludeNewer en;
    assert(!en.is_set());
    auto cutoff = std::chrono::system_clock::now() - std::chrono::hours(24);
    ExcludeNewer en2(cutoff);
    assert(en2.is_set());
    auto old = std::chrono::system_clock::now() - std::chrono::hours(48);
    assert(en2.excludes(std::chrono::system_clock::now()));
    assert(!en2.excludes(old));
    std::cout << "  PASS: exclude newer" << std::endl;
}

int main() {
    std::cout << "=== Distribution Types Test Suite ===" << std::endl;
    std::cout << std::endl;

    std::cout << "--- File ---" << std::endl;
    test_file_creation();

    std::cout << "\n--- IndexUrl ---" << std::endl;
    test_index_url_pypi();
    test_index_url_parse();

    std::cout << "\n--- Extensions ---" << std::endl;
    test_source_dist_extension();

    std::cout << "\n--- Distributions ---" << std::endl;
    test_registry_built_wheel();
    test_built_dist_registry();
    test_built_dist_direct_url();
    test_built_dist_path();

    std::cout << "\n--- PackageId ---" << std::endl;
    test_package_id();
    test_package_id_equality();

    std::cout << "\n--- Resolution ---" << std::endl;
    test_resolution();

    std::cout << "\n--- RequiresPython ---" << std::endl;
    test_requires_python();

    std::cout << "\n--- Enums ---" << std::endl;
    test_origin_enum();
    test_hash_policy();

    std::cout << "\n--- ExcludeNewer ---" << std::endl;
    test_exclude_newer();

    std::cout << "\n=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
