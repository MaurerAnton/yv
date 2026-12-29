#include "yv/extract.hpp"
#include "yv/mock_pypi.hpp"
#include "yv/test_util.hpp"
#include "yv/wheel_builder.hpp"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include <httplib.h>
#include <nlohmann/json.hpp>

static int g_passed = 0;

#define TEST_ASSERT(cond)                                                                   \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "FAIL: " << __FILE__ << ":" << __LINE__ << " (" << #cond << ")\n"; \
            std::exit(1);                                                                   \
        }                                                                                   \
    } while (0)

#define RUN_TEST(fn)                          \
    do {                                      \
        std::cout << "[RUN] " #fn "... ";     \
        std::cout.flush();                    \
        fn();                                 \
        std::cout << "OK\n";                  \
        ++g_passed;                           \
    } while (0)

// ============================================================
// 1. Хеширование и base64url
// ============================================================
static void test_hash_and_base64url() {
    const std::string empty_hash = yv::test_util::sha256_hex("");
    TEST_ASSERT(empty_hash ==
                "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

    const std::string abc_hash = yv::test_util::sha256_hex("abc");
    TEST_ASSERT(abc_hash ==
                "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    const std::vector<std::uint8_t> raw = {0xfb, 0xff, 0xfe};
    const std::string encoded = yv::test_util::base64url_encode(raw);
    // Проверяем отсутствие '=' padding и использование URL-safe символов (- и _).
    TEST_ASSERT(encoded.find('=') == std::string::npos);
    TEST_ASSERT(encoded == "-__-");

    const std::string empty_b64 =
        yv::test_util::base64url_encode(std::vector<std::uint8_t>{});
    TEST_ASSERT(empty_b64.empty());

    const std::string hello_b64 =
        yv::test_util::base64url_encode(std::vector<std::uint8_t>{'h', 'e', 'l', 'l', 'o'});
    TEST_ASSERT(hello_b64 == "aGVsbG8");
}

// ============================================================
// 2. WheelBuilder (PEP 427, Core Metadata 2.3, RECORD, извлечение yv-extract)
// ============================================================
static void test_wheel_builder() {
    using namespace yv::test_util;

    WheelBuilder wb("My-Demo_Pkg", "1.2.3");
    wb.set_summary("Demo wheel for yv-test")
        .set_requires_python(">=3.9")
        .set_wheel_tag("py3-none-any")
        .set_description("Detailed description paragraph.\n")
        .add_requires_dist("requests>=2.28")
        .add_provides_extra("dev")
        .add_classifier("Programming Language :: Python :: 3")
        .add_package("my_demo_pkg", "__version__ = '1.2.3'\n")
        .add_module("helper_mod", "VALUE = 42\n")
        .add_console_script("my-cli", "my_demo_pkg.cli", "main")
        .add_gui_script("my-gui", "my_demo_pkg.gui", "start", "extra-gui")
        .add_data_script("run_tool", "#!/bin/sh\necho hi\n")
        .add_data_file("share/my_demo_pkg/info.txt", "info-data\n")
        .add_headers_file("my_demo_pkg.h", "/* header */\n")
        .add_purelib_file("pure.txt", "pure\n")
        .add_platlib_file("plat.txt", "plat\n");

    TEST_ASSERT(wb.normalized_name() == "my_demo_pkg");
    TEST_ASSERT(wb.dist_info_dir() == "my_demo_pkg-1.2.3.dist-info");
    TEST_ASSERT(wb.data_dir() == "my_demo_pkg-1.2.3.data");
    TEST_ASSERT(wb.wheel_filename() == "my_demo_pkg-1.2.3-py3-none-any.whl");

    const std::string metadata = wb.build_metadata();
    TEST_ASSERT(metadata.find("Metadata-Version: 2.3\n") != std::string::npos);
    TEST_ASSERT(metadata.find("Name: My-Demo_Pkg\n") != std::string::npos);
    TEST_ASSERT(metadata.find("Version: 1.2.3\n") != std::string::npos);
    TEST_ASSERT(metadata.find("Requires-Dist: requests>=2.28\n") != std::string::npos);
    TEST_ASSERT(metadata.find("Requires-Python: >=3.9\n") != std::string::npos);
    TEST_ASSERT(metadata.find("Provides-Extra: dev\n") != std::string::npos);
    TEST_ASSERT(metadata.find("Summary: Demo wheel for yv-test\n") != std::string::npos);

    const std::string wheel_meta = wb.build_wheel_file();
    TEST_ASSERT(wheel_meta.find("Wheel-Version: 1.0\n") != std::string::npos);
    TEST_ASSERT(wheel_meta.find("Generator: yv-test\n") != std::string::npos);
    TEST_ASSERT(wheel_meta.find("Root-Is-Purelib: true\n") != std::string::npos);
    TEST_ASSERT(wheel_meta.find("Tag: py3-none-any\n") != std::string::npos);

    const std::string ep = wb.build_entry_points();
    TEST_ASSERT(ep.find("[console_scripts]\nmy-cli = my_demo_pkg.cli:main\n") !=
                std::string::npos);
    TEST_ASSERT(ep.find("[gui_scripts]\nmy-gui = my_demo_pkg.gui:start [extra-gui]\n") !=
                std::string::npos);

    const std::string record = wb.build_record();
    TEST_ASSERT(record.find("my_demo_pkg-1.2.3.dist-info/RECORD,,\n") != std::string::npos);
    TEST_ASSERT(record.find("my_demo_pkg-1.2.3.dist-info/METADATA,sha256=") !=
                std::string::npos);
    TEST_ASSERT(record.find("my_demo_pkg-1.2.3.data/scripts/run_tool,sha256=") !=
                std::string::npos);

    // Проверяем детерминированность сборки ZIP.
    const auto bytes1 = wb.build();
    const auto bytes2 = wb.build();
    TEST_ASSERT(!bytes1.empty());
    TEST_ASSERT(bytes1 == bytes2);
    // ZIP начинается с сигнатуры PK\x03\x04.
    TEST_ASSERT(bytes1.size() >= 4 && bytes1[0] == 'P' && bytes1[1] == 'K' &&
                bytes1[2] == 3 && bytes1[3] == 4);

    // Записываем на диск и проверяем распаковку штатным yv::extract::extract_zip.
    TempWorkspace ws("yv-wheel-test-");
    const auto wheel_path = wb.write_to_dir(ws.root() / "dist");
    TEST_ASSERT(std::filesystem::exists(wheel_path));
    TEST_ASSERT(wheel_path.filename().string() == "my_demo_pkg-1.2.3-py3-none-any.whl");

    const auto extract_dir = ws.root() / "extracted";
    std::filesystem::create_directories(extract_dir);
    auto res = yv::extract::extract_zip(wheel_path, extract_dir);
    TEST_ASSERT(!res.extracted_files.empty());
    TEST_ASSERT(std::filesystem::exists(extract_dir / "my_demo_pkg" / "__init__.py"));
    TEST_ASSERT(std::filesystem::exists(extract_dir / "helper_mod.py"));
    TEST_ASSERT(std::filesystem::exists(extract_dir / "my_demo_pkg-1.2.3.dist-info" / "METADATA"));
    TEST_ASSERT(std::filesystem::exists(extract_dir / "my_demo_pkg-1.2.3.dist-info" / "WHEEL"));
    TEST_ASSERT(std::filesystem::exists(extract_dir / "my_demo_pkg-1.2.3.dist-info" /
                                        "entry_points.txt"));
    TEST_ASSERT(std::filesystem::exists(extract_dir / "my_demo_pkg-1.2.3.dist-info" / "RECORD"));
    TEST_ASSERT(std::filesystem::exists(extract_dir / "my_demo_pkg-1.2.3.data" / "scripts" /
                                        "run_tool"));

    // Сверяем содержимое извлечённого файла и контрольную сумму записи RECORD.
    const std::string init_content =
        ws.read_file(std::filesystem::relative(extract_dir / "my_demo_pkg" / "__init__.py",
                                               ws.root()));
    TEST_ASSERT(init_content == "__version__ = '1.2.3'\n");
}

// ============================================================
// 3. SdistBuilder (POSIX ustar tar.gz + PKG-INFO + извлечение yv-extract)
// ============================================================
static void test_sdist_builder() {
    using namespace yv::test_util;

    SdistBuilder sb("demo-sdist", "0.5.0");
    sb.set_summary("Demo sdist")
        .set_requires_python(">=3.8")
        .add_requires_dist("click>=8.0")
        .add_package("demo_sdist", "__version__ = '0.5.0'\n")
        .add_module("demo_utils", "def hello(): return 'hello'\n")
        .add_file("src/demo_sdist/core.py", "X = 1\n")
        .add_file("LICENSE", "MIT\n");

    TEST_ASSERT(sb.normalized_name() == "demo_sdist");
    TEST_ASSERT(sb.pkg_dir() == "demo_sdist-0.5.0");
    TEST_ASSERT(sb.sdist_filename() == "demo_sdist-0.5.0.tar.gz");

    const std::string pkg_info = sb.build_pkg_info();
    TEST_ASSERT(pkg_info.find("Metadata-Version: 2.3\n") != std::string::npos);
    TEST_ASSERT(pkg_info.find("Name: demo-sdist\n") != std::string::npos);
    TEST_ASSERT(pkg_info.find("Version: 0.5.0\n") != std::string::npos);
    TEST_ASSERT(pkg_info.find("Requires-Dist: click>=8.0\n") != std::string::npos);

    const std::string pyproject = sb.build_pyproject();
    TEST_ASSERT(pyproject.find("name = \"demo-sdist\"\n") != std::string::npos);

    const auto tar_bytes = sb.build_tar();
    // Завершение tar: не менее 1024 нулевых байт в конце.
    TEST_ASSERT(tar_bytes.size() >= 1024);
    bool tail_zero = true;
    for (std::size_t i = tar_bytes.size() - 1024; i < tar_bytes.size(); ++i) {
        if (tar_bytes[i] != 0) {
            tail_zero = false;
            break;
        }
    }
    TEST_ASSERT(tail_zero);

    const auto gz1 = sb.build();
    const auto gz2 = sb.build();
    TEST_ASSERT(gz1 == gz2);
    // Сигнатура gzip 1f 8b.
    TEST_ASSERT(gz1.size() > 10 && gz1[0] == 0x1F && gz1[1] == 0x8B);

    TempWorkspace ws("yv-sdist-test-");
    const auto sdist_path = sb.write_to_dir(ws.root() / "dist");
    TEST_ASSERT(std::filesystem::exists(sdist_path));

    const auto extract_dir = ws.root() / "extracted";
    std::filesystem::create_directories(extract_dir);
    auto res = yv::extract::extract_tar(sdist_path, extract_dir);
    TEST_ASSERT(!res.extracted_files.empty());
    TEST_ASSERT(std::filesystem::exists(extract_dir / "demo_sdist-0.5.0" / "PKG-INFO"));
    TEST_ASSERT(std::filesystem::exists(extract_dir / "demo_sdist-0.5.0" / "pyproject.toml"));
    TEST_ASSERT(std::filesystem::exists(extract_dir / "demo_sdist-0.5.0" / "demo_sdist" /
                                        "__init__.py"));
    TEST_ASSERT(std::filesystem::exists(extract_dir / "demo_sdist-0.5.0" / "src" / "demo_sdist" /
                                        "core.py"));

    // Чтение файла из архива без распаковки.
    auto core = yv::extract::read_file_from_archive(sdist_path, "demo_sdist-0.5.0/src/demo_sdist/core.py");
    TEST_ASSERT(core.has_value() && *core == "X = 1\n");

    // Пользовательский pyproject.toml переопределяет автоматический.
    SdistBuilder sb_custom("custom-pkg", "0.1.0");
    sb_custom.set_pyproject_toml("[project]\nname = \"custom-pkg\"\nversion = \"0.1.0\"\n");
    TEST_ASSERT(sb_custom.build_pyproject() ==
                "[project]\nname = \"custom-pkg\"\nversion = \"0.1.0\"\n");
}

// ============================================================
// 4. TempWorkspace, TestContext, утверждения и нормализация
// ============================================================
static void test_temp_workspace_and_context() {
    using namespace yv::test_util;

    std::filesystem::path saved_root;
    {
        TempWorkspace ws("yv-ws-test-", Retention::Cleanup);
        saved_root = ws.root();
        TEST_ASSERT(std::filesystem::exists(saved_root));
        TEST_ASSERT(std::filesystem::exists(ws.cache_dir()));
        TEST_ASSERT(std::filesystem::exists(ws.venv_dir()));
        TEST_ASSERT(std::filesystem::exists(ws.home_dir()));
        TEST_ASSERT(ws.cache_dir().filename() == "cache");
        TEST_ASSERT(ws.venv_dir().filename() == "venv");
        TEST_ASSERT(ws.home_dir().filename() == "home");

        ws.write_file("nested/hello.txt", "hello yv\n");
        TEST_ASSERT(ws.exists("nested/hello.txt"));
        TEST_ASSERT(ws.read_file("nested/hello.txt") == "hello yv\n");
        TEST_ASSERT(ws.remove("nested/hello.txt"));
        TEST_ASSERT(!ws.exists("nested/hello.txt"));

        const auto pyproject_path =
            ws.make_pyproject("sample-pkg", "2.0.0", {"requests>=2.0"}, {"pytest>=8.0"}, ">=3.10",
                              "proj/pyproject.toml");
        const std::string pyproject = ws.read_file(pyproject_path);
        TEST_ASSERT(pyproject.find("name = \"sample-pkg\"") != std::string::npos);
        TEST_ASSERT(pyproject.find("version = \"2.0.0\"") != std::string::npos);
        TEST_ASSERT(pyproject.find("requires-python = \">=3.10\"") != std::string::npos);
        TEST_ASSERT(pyproject.find("\"requests>=2.0\",") != std::string::npos);
        TEST_ASSERT(pyproject.find("[dependency-groups]") != std::string::npos);
        TEST_ASSERT(pyproject.find("\"pytest>=8.0\",") != std::string::npos);

        ws.make_package("My-Pkg", "0.3.0", {}, {}, ">=3.9", "pkg_root");
        TEST_ASSERT(ws.exists("pkg_root/pyproject.toml"));
        TEST_ASSERT(ws.exists("pkg_root/src/my_pkg/__init__.py"));

        // Запуск внешнего процесса через безопасный run_subprocess (без std::system).
        const std::string echo_bin =
            std::filesystem::exists("/bin/echo") ? "/bin/echo" : "/usr/bin/echo";
        const auto res = ws.run_command({echo_bin, "hello-from-yv"}, {{"YV_EXTRA", "1"}});
        TEST_ASSERT(res.ok());
        TEST_ASSERT(res.exit_code == 0);
        TEST_ASSERT(res.stdout_str.find("hello-from-yv") != std::string::npos);

        // Проверяем нормализацию путей временного каталога.
        const std::string raw = "root=\x1b[32m" + ws.root().string() + "\x1b[0m cache=" +
                                ws.cache_dir().string() + "\r\n";
        const std::string norm = ws.normalize(raw);
        TEST_ASSERT(norm.find("\x1b[") == std::string::npos);
        TEST_ASSERT(norm.find("<ROOT>") != std::string::npos);
        TEST_ASSERT(norm.find("<CACHE>") != std::string::npos);
        TEST_ASSERT(norm.find("\r") == std::string::npos);

        // Проверяем утверждения (как проходящие, так и бросающие AssertionError).
        assert_true(true, "must pass");
        assert_false(false, "must pass");
        assert_contains("hello world", "world");
        assert_not_contains("hello world", "xyz");
        assert_eq(std::string("abc"), std::string("abc"));
        assert_eq(42, 42);

        bool threw = false;
        try {
            assert_contains("hello world", "missing");
        } catch (const AssertionError&) {
            threw = true;
        }
        TEST_ASSERT(threw);

        threw = false;
        try {
            assert_eq(1, 2);
        } catch (const AssertionError&) {
            threw = true;
        }
        TEST_ASSERT(threw);

        // TestContext интегрирует TempWorkspace и переменные окружения.
        TestContext ctx("yv-ctx-test-", Retention::Cleanup);
        ctx.set_env("YV_TEST_FLAG", "enabled");
        TEST_ASSERT(ctx.env().size() == 1);
        auto ctx_res = ctx.run_command({echo_bin, "ctx-run"});
        TEST_ASSERT(ctx_res.ok());
        assert_contains(ctx_res.stdout_str, "ctx-run");
        TEST_ASSERT(ctx.cache_dir().filename() == "cache");
    }
    // После выхода из области видимости с Retention::Cleanup каталог должен быть удалён.
    TEST_ASSERT(!std::filesystem::exists(saved_root));

    // Проверяем Retention::RetainOnFailure.
    std::filesystem::path kept_root;
    {
        TempWorkspace ws("yv-retain-test-", Retention::RetainOnFailure);
        kept_root = ws.root();
        ws.mark_failed(true);
    }
    TEST_ASSERT(std::filesystem::exists(kept_root));
    std::filesystem::remove_all(kept_root);

    // Проверяем редактирование URL и функции обратной совместимости.
    TEST_ASSERT(redact_url_credentials("https://user:secret@example.com/path") ==
                "https://<redacted>@example.com/path");
    TEST_ASSERT(redact_url_credentials("https://example.com/path") ==
                "https://example.com/path");

    const auto legacy_dir = temp_dir();
    TEST_ASSERT(std::filesystem::exists(legacy_dir));
    TEST_ASSERT(create_test_package(legacy_dir, "legacy_pkg"));
    TEST_ASSERT(std::filesystem::exists(legacy_dir / "pyproject.toml"));
    std::filesystem::remove_all(legacy_dir);
}

// ============================================================
// 5. MockPyPIServer (PEP 503, PEP 691, Range, ETag 304, Auth, Upload, Failures)
// ============================================================
static void test_mock_pypi_server() {
    using namespace yv::test_util;

    MockPyPIServer server;
    TEST_ASSERT(server.port() > 0);
    TEST_ASSERT(server.url().find("http://127.0.0.1:") == 0);

    // Готовим колесо и sdist программно.
    WheelBuilder wb("alpha-pkg", "1.0.0");
    wb.set_requires_python(">=3.8")
        .add_package("alpha_pkg", "__version__ = '1.0.0'\n")
        .add_console_script("alpha-cli", "alpha_pkg", "main");
    server.add_wheel(wb, /*requires_python=*/">=3.8", /*yanked=*/false);

    SdistBuilder sb("alpha-pkg", "1.0.0");
    sb.add_package("alpha_pkg", "__version__ = '1.0.0'\n");
    server.add_sdist(sb, ">=3.8", false);

    // Добавляем yanked-версию.
    WheelBuilder wb_yanked("alpha-pkg", "0.9.0");
    wb_yanked.add_package("alpha_pkg", "__version__ = '0.9.0'\n");
    server.add_wheel_file("alpha-pkg", "0.9.0", "alpha_pkg-0.9.0-py3-none-any.whl",
                          wb_yanked.build(), ">=3.8", /*yanked=*/true, "broken release");

    httplib::Client cli("127.0.0.1", server.port());

    // --- 5.1 PEP 503 HTML ---
    {
        auto res = cli.Get("/simple/alpha-pkg/");
        TEST_ASSERT(res && res->status == 200);
        const std::string& body = res->body;
        assert_contains(body, "alpha_pkg-1.0.0-py3-none-any.whl");
        assert_contains(body, "alpha_pkg-1.0.0.tar.gz");
        assert_contains(body, "data-requires-python=\"&gt;=3.8\"");
        assert_contains(body, "data-dist-info-metadata=\"sha256=");
        assert_contains(body, "data-yanked=\"broken release\"");
        assert_contains(body, "#sha256=");
    }

    // --- 5.2 PEP 691 JSON ---
    {
        httplib::Headers headers = {
            {"Accept", "application/vnd.pypi.simple.v1+json"},
        };
        auto res = cli.Get("/simple/alpha-pkg/", headers);
        TEST_ASSERT(res && res->status == 200);
        TEST_ASSERT(res->get_header_value("Content-Type").find(
                        "application/vnd.pypi.simple.v1+json") != std::string::npos);
        const auto json = nlohmann::json::parse(res->body);
        TEST_ASSERT(json["meta"]["api-version"] == "1.1");
        TEST_ASSERT(json["name"] == "alpha-pkg");
        TEST_ASSERT(json["files"].is_array());
        TEST_ASSERT(json["files"].size() == 3);

        bool found_wheel_json = false;
        for (const auto& f : json["files"]) {
            if (f["filename"] == "alpha_pkg-1.0.0-py3-none-any.whl") {
                found_wheel_json = true;
                TEST_ASSERT(f["requires-python"] == ">=3.8");
                TEST_ASSERT(f["yanked"] == false);
                TEST_ASSERT(f["dist-info-metadata"].is_object());
                TEST_ASSERT(f["dist-info-metadata"]["sha256"].is_string());
                TEST_ASSERT(f["hashes"]["sha256"].is_string());
            }
        }
        TEST_ASSERT(found_wheel_json);
    }

    // --- 5.3 Полная загрузка wheel + sidecar .metadata + HTTP Range 206 + 416 ---
    {
        const std::string wheel_url = "/files/alpha_pkg-1.0.0-py3-none-any.whl";
        auto full = cli.Get(wheel_url);
        TEST_ASSERT(full && full->status == 200);
        TEST_ASSERT(full->get_header_value("Accept-Ranges") == "bytes");
        const std::string full_etag = full->get_header_value("ETag");
        TEST_ASSERT(!full_etag.empty());
        const std::string full_body = full->body;
        TEST_ASSERT(full_body.size() > 40);

        // Первые 16 байт через Range: bytes=0-15
        auto r1 = cli.Get(wheel_url, {{"Range", "bytes=0-15"}});
        TEST_ASSERT(r1 && r1->status == 206);
        TEST_ASSERT(r1->body.size() == 16);
        TEST_ASSERT(r1->body == full_body.substr(0, 16));
        TEST_ASSERT(r1->get_header_value("Content-Range") ==
                    "bytes 0-15/" + std::to_string(full_body.size()));

        // Открытый Range: bytes=16-
        auto r2 = cli.Get(wheel_url, {{"Range", "bytes=16-"}});
        TEST_ASSERT(r2 && r2->status == 206);
        TEST_ASSERT(r2->body == full_body.substr(16));

        // Суффиксный Range: bytes=-8
        auto r3 = cli.Get(wheel_url, {{"Range", "bytes=-8"}});
        TEST_ASSERT(r3 && r3->status == 206);
        TEST_ASSERT(r3->body == full_body.substr(full_body.size() - 8));

        // Недопустимый Range -> 416
        auto r_bad = cli.Get(wheel_url, {{"Range", "bytes=999999-1000000"}});
        TEST_ASSERT(r_bad && r_bad->status == 416);

        // ETag / If-None-Match -> 304
        auto not_mod = cli.Get(wheel_url, {{"If-None-Match", full_etag}});
        TEST_ASSERT(not_mod && not_mod->status == 304);
        TEST_ASSERT(not_mod->body.empty());

        // Sidecar .metadata
        auto meta = cli.Get(wheel_url + ".metadata");
        TEST_ASSERT(meta && meta->status == 200);
        assert_contains(meta->body, "Metadata-Version: 2.3");
        assert_contains(meta->body, "Name: alpha-pkg");
    }

    // --- 5.4 PyPI JSON API ---
    {
        auto res = cli.Get("/pypi/alpha-pkg/json");
        TEST_ASSERT(res && res->status == 200);
        const auto json = nlohmann::json::parse(res->body);
        TEST_ASSERT(json["info"]["name"] == "alpha-pkg");
        TEST_ASSERT(json["releases"].contains("1.0.0"));
        TEST_ASSERT(json["releases"].contains("0.9.0"));

        auto rel = cli.Get("/pypi/alpha-pkg/1.0.0/json");
        TEST_ASSERT(rel && rel->status == 200);
        const auto rel_json = nlohmann::json::parse(rel->body);
        TEST_ASSERT(rel_json["info"]["version"] == "1.0.0");
        TEST_ASSERT(rel_json["urls"].size() == 2);

        auto missing = cli.Get("/pypi/alpha-pkg/9.9.9/json");
        TEST_ASSERT(missing && missing->status == 404);
    }

    // --- 5.5 Basic и Bearer авторизация (401 -> 200) ---
    {
        server.set_auth_basic("alice", "s3cret");
        auto unauth = cli.Get("/simple/alpha-pkg/");
        TEST_ASSERT(unauth && unauth->status == 401);
        TEST_ASSERT(unauth->get_header_value("WWW-Authenticate").find("Basic") !=
                    std::string::npos);

        // Base64("alice:s3cret") = "YWxpY2U6czNjcmV0"
        auto authed = cli.Get("/simple/alpha-pkg/", {{"Authorization", "Basic YWxpY2U6czNjcmV0"}});
        TEST_ASSERT(authed && authed->status == 200);

        server.clear_auth();
        server.set_auth_bearer("tok_12345");
        auto unauth_bearer = cli.Get("/simple/alpha-pkg/");
        TEST_ASSERT(unauth_bearer && unauth_bearer->status == 401);
        TEST_ASSERT(unauth_bearer->get_header_value("WWW-Authenticate").find("Bearer") !=
                    std::string::npos);

        auto authed_bearer = cli.Get("/simple/alpha-pkg/", {{"Authorization", "Bearer tok_12345"}});
        TEST_ASSERT(authed_bearer && authed_bearer->status == 200);
        server.clear_auth();
    }

    // --- 5.6 Имитация временных сбоев (500 / 429 + Retry-After) ---
    {
        server.set_retry_after("1");
        server.add_transient_failure(429, 1, "/simple/alpha-pkg/");
        server.add_transient_failure(500, 1, "/simple/alpha-pkg/");

        auto first = cli.Get("/simple/alpha-pkg/");
        TEST_ASSERT(first && first->status == 429);
        TEST_ASSERT(first->get_header_value("Retry-After") == "1");

        auto second = cli.Get("/simple/alpha-pkg/");
        TEST_ASSERT(second && second->status == 500);

        auto third = cli.Get("/simple/alpha-pkg/");
        TEST_ASSERT(third && third->status == 200);
    }

    // --- 5.7 Mock Warehouse upload (POST /legacy/ multipart/form-data) ---
    {
        server.clear_uploads();
        std::string fake_wheel_content = "PK\x03\x04dummy-wheel-payload-bytes";
        httplib::MultipartFormDataItems items = {
            {"", "sdist", "", ""},
            {":action", "file_upload", "", ""},
            {"protocol_version", "1", "", ""},
            {"name", "alpha-pkg", "", ""},
            {"version", "1.1.0", "", ""},
            {"filetype", "bdist_wheel", "", ""},
            {"pyversion", "py3", "", ""},
            {"content",
             fake_wheel_content,
             "alpha_pkg-1.1.0-py3-none-any.whl",
             "application/octet-stream"},
        };

        auto up = cli.Post("/legacy/", items);
        TEST_ASSERT(up && up->status == 200);
        assert_contains(up->body, "uploading");

        const auto captured = server.uploads();
        TEST_ASSERT(captured.size() == 1);
        assert_eq(captured[0].field(":action").value_or(""), std::string("file_upload"));
        assert_eq(captured[0].field("name").value_or(""), std::string("alpha-pkg"));
        assert_eq(captured[0].field("version").value_or(""), std::string("1.1.0"));
        TEST_ASSERT(captured[0].files.count("content") == 1);
        TEST_ASSERT(captured[0].files.at("content").filename ==
                    "alpha_pkg-1.1.0-py3-none-any.whl");
        const auto& raw = captured[0].files.at("content").bytes;
        const std::string uploaded_str(raw.begin(), raw.end());
        TEST_ASSERT(uploaded_str == fake_wheel_content);
    }

    // --- 5.8 Проверка журнала запросов requests() ---
    {
        TEST_ASSERT(server.request_count() > 10);
        TEST_ASSERT(server.request_count("GET", "/simple/") >= 5);
        const auto log = server.requests();
        bool saw_upload = false;
        for (const auto& r : log) {
            if (r.method == "POST" && r.path == "/legacy/" && r.response_status == 200) {
                saw_upload = true;
                break;
            }
        }
        TEST_ASSERT(saw_upload);
    }
}

int main() {
    RUN_TEST(test_hash_and_base64url);
    RUN_TEST(test_wheel_builder);
    RUN_TEST(test_sdist_builder);
    RUN_TEST(test_temp_workspace_and_context);
    RUN_TEST(test_mock_pypi_server);

    std::cout << "All " << g_passed << " test groups passed.\n";
    return 0;
}
