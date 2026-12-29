#include "yv/client.hpp"
#include "yv/cache.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>

#include <httplib.h>

using namespace yv::client;

// ============================================================
// 1. Connectivity и Linehaul
// ============================================================

static void test_connectivity_and_linehaul() {
    bool reachable = Connectivity::check_pypi(std::chrono::seconds(2));
    std::cout << "  PyPI reachable: " << (reachable ? "yes" : "no") << std::endl;
    std::cout << "  offline check: " << (Connectivity::is_offline() ? "offline" : "online") << std::endl;

    // Проверка UV_OFFLINE=1
    unsetenv("UV_OFFLINE");
    assert(!Connectivity::is_offline());
    setenv("UV_OFFLINE", "1", 1);
    assert(Connectivity::is_offline());
    assert(!Connectivity::check_url("http://127.0.0.1:1/", std::chrono::seconds(1)));
    unsetenv("UV_OFFLINE");
    assert(!Connectivity::is_offline());

    Linehaul lh = Linehaul::from_env();
    lh.install_id = "test-install-id";
    lh.system_os = "Linux";
    lh.system_arch = "x86_64";
    auto hdrs = lh.to_headers();
    assert(hdrs["X-PyPI-LI-install-id"] == "test-install-id");
    assert(hdrs["X-PyPI-LI-system-os"] == "Linux");
    assert(hdrs["X-PyPI-LI-installer"] == "yv");
    std::cout << "  PASS: connectivity & linehaul" << std::endl;
}

// ============================================================
// 2. RetryPolicy и Retry-After
// ============================================================

static void test_retry_policy() {
    RetryPolicy policy;
    assert(policy.max_retries == 3);
    for (int s : {429, 500, 502, 503, 504}) assert(RetryPolicy::is_retryable_status(s));
    assert(!RetryPolicy::is_retryable_status(404));
    assert(policy.for_response(503, "GET") == RetryDecision::Retry);
    assert(policy.for_response(503, "POST") == RetryDecision::None);

    auto ra = parse_retry_after("5");
    assert(ra.has_value() && ra->count() == 5000);
    auto dt = parse_http_date("Sun, 06 Nov 1994 08:49:37 GMT");
    assert(dt.has_value() && format_http_date(*dt) == "Sun, 06 Nov 1994 08:49:37 GMT");

    auto d1 = policy.backoff_delay(1, std::nullopt, 42);
    assert(d1 >= std::chrono::milliseconds(0) && d1 <= policy.max_delay);
    auto d_ra = policy.backoff_delay(1, std::chrono::milliseconds(1500), 42);
    assert(d_ra == std::chrono::milliseconds(1500));
    std::cout << "  PASS: retry policy & Retry-After" << std::endl;
}

// ============================================================
// 3. PEP 503 HTML парсер
// ============================================================

static void test_pep503_html_parser() {
    std::string html = R"(<!DOCTYPE html>
<html>
<head>
  <meta name="pypi:project-status" content="deprecated">
  <meta name="pypi:project-status-reason" content="Use newpkg instead">
</head>
<body>
  <a href="https://files.example.com/packages/demo-1.0.0-py3-none-any.whl#sha256=deadbeef"
     data-requires-python="&gt;=3.9"
     data-core-metadata="sha256=cafebabe"
     data-yanked="broken build">demo-1.0.0-py3-none-any.whl</a>
  <a href="demo-1.1.0.tar.gz#md5=1234"
     data-dist-info-metadata="true">demo-1.1.0.tar.gz</a>
</body>
</html>)";

    auto parsed = parse_simple_html(html, "https://pypi.org/simple/demo/");
    assert(parsed.has_value());
    assert(parsed->project_status.is_deprecated());
    assert(parsed->project_status.reason.has_value());
    assert(parsed->files.size() == 2);

    // Отсортировано по имени файла: demo-1.0.0... потом demo-1.1.0...
    const auto& f0 = parsed->files[0];
    assert(f0.filename == "demo-1.0.0-py3-none-any.whl");
    assert(f0.url == "https://files.example.com/packages/demo-1.0.0-py3-none-any.whl");
    assert(f0.hashes.sha256.has_value());
    assert(f0.requires_python_raw == ">=3.9");
    assert(f0.requires_python.has_value());
    assert(f0.is_yanked());
    assert(f0.yanked.has_value() && f0.yanked->kind == yv::pypi::Yanked::Kind::Reason);
    assert(f0.core_metadata.has_value() && f0.core_metadata->available());
    assert(f0.core_metadata->kind == yv::pypi::CoreMetadataField::Kind::Hashes);

    // Относительный URL разрешён относительно base URL
    const auto& f1 = parsed->files[1];
    assert(f1.filename == "demo-1.1.0.tar.gz");
    assert(f1.url == "https://pypi.org/simple/demo/demo-1.1.0.tar.gz");
    assert(f1.hashes.md5.has_value());
    assert(!f1.is_yanked());
    assert(f1.core_metadata.has_value() && f1.core_metadata->kind == yv::pypi::CoreMetadataField::Kind::Bool);

    // URL .metadata sidecar
    assert(dist_info_metadata_url("https://x.org/a-1.0-py3-none-any.whl#sha256=abc") ==
           "https://x.org/a-1.0-py3-none-any.whl.metadata");
    std::cout << "  PASS: PEP 503 HTML parser" << std::endl;
}

// ============================================================
// 4. PEP 691 JSON парсер
// ============================================================

static void test_pep691_json_parser() {
    std::string json = R"({
  "meta": {"api-version": "1.1"},
  "name": "demo",
  "versions": ["1.0.0"],
  "files": [
    {
      "filename": "demo-1.0.0-py3-none-any.whl",
      "url": "https://files.example.com/demo-1.0.0-py3-none-any.whl",
      "hashes": {"sha256": "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"},
      "requires-python": ">=3.10",
      "size": 12345,
      "yanked": "security issue",
      "core-metadata": {"sha256": "abcd"}
    }
  ]
})";

    auto parsed = parse_simple_json(json, "https://pypi.org/simple/demo/");
    assert(parsed.has_value());
    assert(parsed->simple.files.size() == 1);
    const auto& f = parsed->simple.files[0];
    assert(f.filename == "demo-1.0.0-py3-none-any.whl");
    assert(f.hashes.sha256.has_value());
    assert(f.size.value() == 12345);
    assert(f.is_yanked());
    assert(f.core_metadata.has_value() && f.core_metadata->available());
    std::cout << "  PASS: PEP 691 JSON parser" << std::endl;
}

// ============================================================
// 5. HTTP-кэш (сериализация, свежесть, 304 Not Modified)
// ============================================================

static void test_http_cache_serialization() {
    auto now = std::chrono::system_clock::now();
    std::map<std::string, std::string> hdrs = {
        {"Content-Type", "application/json"},
        {"ETag", "\"v1\""},
        {"Last-Modified", "Sun, 06 Nov 1994 08:49:37 GMT"},
        {"Cache-Control", "max-age=60"},
    };
    auto entry = HttpCache::make_entry_from_response("https://pypi.org/simple/demo/", 200, hdrs, "{\"ok\":true}", now);
    assert(entry.is_fresh(now + std::chrono::seconds(30)));
    assert(!entry.is_fresh(now + std::chrono::seconds(120)));

    std::string serialized = entry.serialize();
    auto restored = HttpCacheEntry::deserialize(serialized);
    assert(restored.has_value());
    assert(restored->url == entry.url);
    assert(restored->status_code == 200);
    assert(restored->etag == "\"v1\"");
    assert(restored->body == "{\"ok\":true}");
    assert(restored->ttl_seconds.value() == 60);

    // Применение 304 Not Modified обновляет время и сохраняет тело
    std::map<std::string, std::string> h304 = {{"Cache-Control", "max-age=120"}, {"ETag", "\"v1\""}};
    auto refreshed = HttpCache::apply_not_modified(*restored, h304, now + std::chrono::seconds(100));
    assert(refreshed.body == "{\"ok\":true}");
    assert(refreshed.is_fresh(now + std::chrono::seconds(180)));
    std::cout << "  PASS: HTTP cache serialization & 304" << std::endl;
}

// ============================================================
// 6. FlatIndex и CachedClient (legacy совместимость)
// ============================================================

static void test_flat_index_and_cached_client() {
    std::string html = R"(<html><body>
<a href="https://pypi.org/simple/numpy/">numpy</a>
<a href="https://pypi.org/simple/scipy/">scipy</a>
</body></html>)";
    auto idx = FlatIndex::parse(html);
    assert(idx.packages().size() >= 2);
    auto urls = idx.find_package_urls("numpy");
    assert(!urls.empty());

    auto empty_idx = FlatIndex::parse("<html></html>");
    assert(empty_idx.packages().empty());
    assert(empty_idx.find_package_urls("nonexistent").empty());

    CachedClient cc;
    assert(!cc.is_fresh("test-key"));
    cc.set_cached("test-key", "cached-response");
    assert(cc.is_fresh("test-key"));
    auto v = cc.get_cached("test-key");
    assert(v && *v == "cached-response");

    RegistryClient rc;
    rc.set_cache_dir("/tmp/yv-test-cache");
    std::cout << "  PASS: flat index & cached client" << std::endl;
}

// ============================================================
// 7. Живой round-trip против httplib::Server (503 retry, ETag 304, Range 206)
// ============================================================

static void test_mock_pypi_server() {
    httplib::Server svr;
    std::atomic<int> flaky_hits{0};
    std::atomic<int> etag_hits{0};

    // 1. /flaky: первые 2 запроса возвращают 503, третий — 200 OK
    svr.Get("/flaky", [&](const httplib::Request&, httplib::Response& res) {
        int n = ++flaky_hits;
        if (n < 3) {
            res.status = 503;
            res.set_header("Retry-After", "0");
            res.set_content("busy", "text/plain");
        } else {
            res.status = 200;
            res.set_content("recovered", "text/plain");
        }
    });

    // 2. /simple/demo/ с ETag и поддержкой If-None-Match -> 304
    const std::string etag_val = "\"demo-v1\"";
    const std::string pep503_page =
        "<html><head><meta name=\"pypi:project-status\" content=\"active\"></head><body>"
        "<a href=\"/packages/demo-1.0.0-py3-none-any.whl#sha256=abc\" data-requires-python=\">=3.8\">"
        "demo-1.0.0-py3-none-any.whl</a></body></html>";
    svr.Get("/simple/demo/", [&](const httplib::Request& req, httplib::Response& res) {
        ++etag_hits;
        if (req.get_header_value("If-None-Match") == etag_val) {
            res.status = 304;
            res.set_header("ETag", etag_val);
            res.set_header("Cache-Control", "max-age=60");
        } else {
            res.status = 200;
            res.set_header("ETag", etag_val);
            res.set_header("Cache-Control", "max-age=0");
            res.set_content(pep503_page, "text/html; charset=utf-8");
        }
    });

    // 3. /range с поддержкой Range 206
    const std::string blob = "0123456789ABCDEF";
    svr.Get("/range", [&](const httplib::Request& req, httplib::Response& res) {
        if (req.has_header("Range")) {
            std::string rng = req.get_header_value("Range");
            if (rng == "bytes=4-7") {
                res.status = 206;
                res.set_header("Content-Range", "bytes 4-7/16");
                res.set_content("4567", "application/octet-stream");
                return;
            }
        }
        res.status = 200;
        res.set_content(blob, "application/octet-stream");
    });

    int port = svr.bind_to_any_port("127.0.0.1");
    assert(port > 0);
    std::thread server_thread([&]() { svr.listen_after_bind(); });

    try {
        BaseClientOptions opts;
        opts.retry.base_delay = std::chrono::milliseconds(1);
        opts.retry.max_retries = 3;
        BaseClient client(std::move(opts));

        // 7a. Retry on 503
        auto resp = client.get("http://127.0.0.1:" + std::to_string(port) + "/flaky");
        assert(resp.status_code == 200);
        assert(resp.body == "recovered");
        assert(flaky_hits.load() == 3);

        // 7b. ETag 304 через RegistryClient + HttpCache
        yv::cache::Cache temp_cache = yv::cache::Cache::temp();
        yv::dist::IndexUrl idx("http://127.0.0.1:" + std::to_string(port) + "/simple/");
        RegistryClient reg(std::move(client), std::move(temp_cache));
        yv::PackageName pkg("demo");

        auto first = reg.simple_version_info(pkg, idx, {}, CachePolicy::UseCache);
        assert(first.has_value());
        assert(first->files.size() == 1);
        assert(first->files[0].filename == "demo-1.0.0-py3-none-any.whl");
        assert(etag_hits.load() == 1);

        // Второй запрос с UseCacheAndRefresh должен получить 304 и вернуть тело из кэша
        auto second = reg.simple_version_info(pkg, idx, {}, CachePolicy::UseCacheAndRefresh);
        assert(second.has_value());
        assert(second->files.size() == 1);
        assert(etag_hits.load() == 2);
    } catch (...) {
        svr.stop();
        server_thread.join();
        throw;
    }

    // Проверка Range 206 отдельным curl-запросом через BaseClient
    HttpRequest range_req;
    range_req.url = "http://127.0.0.1:" + std::to_string(port) + "/range";
    range_req.method = "GET";
    range_req.range = std::make_pair<uint64_t, std::optional<uint64_t>>(4, 7);
    BaseClient plain_client;
    auto rresp = plain_client.execute(range_req);
    assert(rresp.status_code == 206);
    assert(rresp.body == "4567");
    assert(rresp.header("Content-Range").value() == "bytes 4-7/16");

    svr.stop();
    server_thread.join();
    std::cout << "  PASS: mock PyPI server (503 retry, ETag 304, Range 206)" << std::endl;
}

int main() {
    std::cout << "=== Client Test Suite ===" << std::endl;
    test_connectivity_and_linehaul();
    test_retry_policy();
    test_pep503_html_parser();
    test_pep691_json_parser();
    test_http_cache_serialization();
    test_flat_index_and_cached_client();
    test_mock_pypi_server();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
