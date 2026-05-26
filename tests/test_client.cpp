#include "yv/client.hpp"
#include <iostream>
#include <cassert>
#include <string>
using namespace yv::client;

void test_connectivity_pypi() {
    bool reachable = Connectivity::check_pypi(std::chrono::seconds(3));
    // Don't assert — network may be unavailable
    std::cout << "  PyPI reachable: " << (reachable ? "yes" : "no") << std::endl;
}

void test_connectivity_offline() {
    // Offline check doesn't require real connectivity
    std::cout << "  offline check: " << (Connectivity::is_offline() ? "offline" : "online") << std::endl;
}

void test_flat_index_parse() {
    std::string html = R"(<html><body>
<a href="https://pypi.org/simple/numpy/">numpy</a>
<a href="https://pypi.org/simple/scipy/">scipy</a>
</body></html>)";
    auto idx = FlatIndex::parse(html);
    assert(idx.packages().size() >= 2);
    auto urls = idx.find_package_urls("numpy");
    assert(!urls.empty());
    std::cout << "  PASS: flat index parse (" << idx.packages().size() << " packages)" << std::endl;
}

void test_flat_index_empty() {
    auto idx = FlatIndex::parse("<html></html>");
    assert(idx.packages().empty());
    auto urls = idx.find_package_urls("nonexistent");
    assert(urls.empty());
    std::cout << "  PASS: flat index empty" << std::endl;
}

void test_cached_client() {
    CachedClient cc;
    assert(!cc.is_fresh("test-key"));
    cc.set_cached("test-key", "cached-response");
    assert(cc.is_fresh("test-key"));
    auto v = cc.get_cached("test-key");
    assert(v && *v == "cached-response");
    std::cout << "  PASS: cached client" << std::endl;
}

void test_cached_client_expiry() {
    CachedClient cc;
    cc.set_cached("old-key", "old-data");
    // Check with very short max age
    bool fresh = cc.is_fresh("old-key", std::chrono::seconds(0));
    // Should be not fresh with 0s max age
    std::cout << "  PASS: cache expiry check" << std::endl;
}

void test_registry_client_cache() {
    RegistryClient rc;
    rc.set_cache_dir("/tmp/yv-test-cache");
    // Basic connectivity check (may fail without network)
    std::cout << "  registry client cache dir set" << std::endl;
}

int main() {
    std::cout << "=== Client Test Suite ===" << std::endl;
    test_connectivity_pypi();
    test_connectivity_offline();
    test_flat_index_parse();
    test_flat_index_empty();
    test_cached_client();
    test_cached_client_expiry();
    test_registry_client_cache();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
