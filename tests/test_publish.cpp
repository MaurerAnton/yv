// Модульные тесты для yv-publish (порт uv-publish 0.14.0).
#include "yv/publish.hpp"
#include "yv/mock_pypi.hpp"
#include "yv/wheel_builder.hpp"

#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace yv::publish;
using yv::test_util::MockPyPIServer;
using yv::test_util::WheelBuilder;
namespace fs = std::filesystem;

namespace {

int g_failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "] "     \
                      << #cond << std::endl;                                 \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

#define CHECK_EQ(a, b)                                                       \
    do {                                                                     \
        auto _va = (a);                                                      \
        auto _vb = (b);                                                      \
        if (!(_va == _vb)) {                                                 \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "] "     \
                      << #a << " != " << #b << std::endl;                    \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

struct TempDir {
    fs::path path;
    TempDir() {
        auto base = fs::temp_directory_path();
        path = base / ("yv-publish-test-" + std::to_string(std::rand()) + "-" +
                       std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void test_distribution_file_hashes_and_metadata() {
    TempDir tmp;
    WheelBuilder wb("demo_pkg", "1.2.3");
    wb.set_summary("A demo package for publish tests")
        .set_requires_python(">=3.9")
        .set_description("Long description here")
        .set_license("MIT")
        .add_requires_dist("click>=8.0")
        .add_classifier("Programming Language :: Python :: 3")
        .add_console_script("demo-cli", "demo_pkg", "main:run")
        .add_package("demo_pkg", "def main(): pass\n");

    auto whl_path = wb.write_to_dir(tmp.path);
    DistributionFile file = DistributionFile::from_path(whl_path);
    CHECK(file.kind == DistributionKind::Wheel);
    CHECK_EQ(file.package_name, "demo-pkg");
    CHECK_EQ(file.package_version, "1.2.3");
    CHECK_EQ(file.raw_filename, wb.wheel_filename());
    CHECK(file.size > 0);

    // Проверка корректности MD5 / SHA-256 / BLAKE2b дайджестов.
    CHECK_EQ(file.md5.algorithm(), yv::pypi::HashAlgorithm::Md5);
    CHECK_EQ(file.md5.digest().size(), 32u);
    CHECK_EQ(file.sha256.algorithm(), yv::pypi::HashAlgorithm::Sha256);
    CHECK_EQ(file.sha256.digest().size(), 64u);
    CHECK_EQ(file.blake2b.algorithm(), yv::pypi::HashAlgorithm::Blake2b256);
    CHECK_EQ(file.blake2b.digest().size(), 64u);

    // Метаданные формы отражают Core Metadata.
    auto fields = build_upload_form_fields(file);
    auto find_val = [&](std::string_view k) -> std::string {
        for (const auto& [fk, fv] : fields) {
            if (fk == k) return fv;
        }
        return "";
    };
    CHECK_EQ(find_val(":action"), "file_upload");
    CHECK_EQ(find_val("protocol_version"), "1");
    CHECK_EQ(find_val("filetype"), "bdist_wheel");
    CHECK_EQ(find_val("name"), "demo_pkg");
    CHECK_EQ(find_val("version"), "1.2.3");
    CHECK_EQ(find_val("pyversion"), "py3");
    CHECK_EQ(find_val("md5_digest"), file.md5.digest());
    CHECK_EQ(find_val("sha256_digest"), file.sha256.digest());
    CHECK_EQ(find_val("blake2_256_digest"), file.blake2b.digest());
    CHECK_EQ(find_val("summary"), "A demo package for publish tests");
    CHECK_EQ(find_val("requires_python"), ">=3.9");
    CHECK_EQ(find_val("license"), "MIT");

    // Проверка sdist (.tar.gz).
    yv::test_util::SdistBuilder sb("demo_pkg", "1.2.3");
    auto sdist_path = sb.write_to_dir(tmp.path);
    DistributionFile sdist = DistributionFile::from_path(sdist_path);
    CHECK(sdist.kind == DistributionKind::SourceDist);
    CHECK_EQ(sdist.package_name, "demo-pkg");
    CHECK_EQ(sdist.package_version, "1.2.3");
    auto sfields = build_upload_form_fields(sdist);
    std::string filetype;
    std::string pyver;
    for (const auto& [k, v] : sfields) {
        if (k == "filetype") filetype = v;
        if (k == "pyversion") pyver = v;
    }
    CHECK_EQ(filetype, "sdist");
    CHECK_EQ(pyver, "source");

    // Невалидное имя файла -> исключение InvalidFilename.
    auto bogus = tmp.path / "not-a-dist.txt";
    {
        std::ofstream out(bogus);
        out << "hi";
    }
    bool threw = false;
    try {
        (void)DistributionFile::from_path(bogus);
    } catch (const PublishError& e) {
        threw = (e.kind() == PublishError::Kind::InvalidFilename);
    }
    CHECK(threw);
}

void test_dry_run_validation() {
    TempDir tmp;
    WheelBuilder wb("drypkg", "0.5.0");
    wb.add_package("drypkg", "x = 1\n");
    auto whl = wb.write_to_dir(tmp.path);

    PublishOptions opts;
    opts.dry_run = true;
    opts.publish_url = "http://127.0.0.1:1/legacy/"; // недостижимый адрес
    auto summary = publish_files({whl}, opts);
    CHECK(summary.dry_run);
    CHECK(summary.ok());
    CHECK_EQ(summary.uploaded.size(), 0u);
    CHECK_EQ(summary.skipped.size(), 0u);
    CHECK_EQ(summary.failed.size(), 0u);
    CHECK_EQ(summary.results.size(), 1u);
    CHECK_EQ(summary.results[0].filename, wb.wheel_filename());
}

void test_upload_auth_and_multipart() {
    TempDir tmp;
    WheelBuilder wb("pubpkg", "2.0.0");
    wb.set_summary("Publish upload test")
        .set_requires_python(">=3.10")
        .add_requires_dist("requests>=2.0")
        .add_classifier("License :: OSI Approved :: MIT License")
        .add_package("pubpkg", "VALUE = 42\n");
    auto whl = wb.write_to_dir(tmp.path);

    MockPyPIServer server;
    server.set_auth_basic("__token__", "pypi-super-secret-token");

    PublishOptions opts;
    opts.publish_url = server.url() + "/legacy/";
    opts.no_attestations = true;
    opts.skip_signing = true;

    // 1. Неверный токен -> 401 Unauthorized.
    opts.token = "wrong-token";
    auto s_bad = publish_files({whl}, opts);
    CHECK(!s_bad.ok());
    CHECK_EQ(s_bad.failed.size(), 1u);
    CHECK_EQ(s_bad.results[0].http_status, 401);
    CHECK(s_bad.results[0].message.find("401") != std::string::npos);

    // 2. Правильный токен -> 200 OK и реальный multipart-захват на сервере.
    server.clear_uploads();
    opts.token = "pypi-super-secret-token";
    auto s_ok = publish_files({whl}, opts);
    CHECK(s_ok.ok());
    CHECK_EQ(s_ok.uploaded.size(), 1u);
    CHECK_EQ(s_ok.uploaded[0], wb.wheel_filename());

    auto captures = server.uploads();
    CHECK_EQ(captures.size(), 1u);
    const auto& cap = captures[0];
    CHECK_EQ(cap.field(":action").value_or(""), "file_upload");
    CHECK_EQ(cap.field("protocol_version").value_or(""), "1");
    CHECK_EQ(cap.field("filetype").value_or(""), "bdist_wheel");
    CHECK_EQ(cap.field("name").value_or(""), "pubpkg");
    CHECK_EQ(cap.field("version").value_or(""), "2.0.0");
    CHECK_EQ(cap.field("requires_python").value_or(""), ">=3.10");

    // Проверка прикреплённого бинарного файла `content`.
    CHECK(cap.files.count("content") == 1u);
    const auto& uploaded = cap.files.at("content");
    CHECK_EQ(uploaded.filename, wb.wheel_filename());
    CHECK(uploaded.bytes.size() == fs::file_size(whl));

    // Проверка совпадения переданных хешей с реальными хешами архива.
    auto dist = DistributionFile::from_path(whl);
    CHECK_EQ(cap.field("md5_digest").value_or(""), dist.md5.digest());
    CHECK_EQ(cap.field("sha256_digest").value_or(""), dist.sha256.digest());
    CHECK_EQ(cap.field("blake2_256_digest").value_or(""), dist.blake2b.digest());

    // Multi-value поля metadata.
    auto multi = cap.multi_fields;
    CHECK(multi.count("requires_dist") == 1u);
    CHECK_EQ(multi["requires_dist"][0], "requests>=2.0");
    CHECK(multi.count("classifiers") == 1u);
}

void test_check_url_skip_existing_and_mismatch() {
    TempDir tmp;
    WheelBuilder wb("checkpkg", "1.0.0");
    wb.add_package("checkpkg", "X = 1\n");
    auto whl = wb.write_to_dir(tmp.path);
    DistributionFile dist = DistributionFile::from_path(whl);

    MockPyPIServer server;
    server.add_wheel(wb); // регистрируем точную копию wheel в Simple API

    // 1. Совпадающий файл в индексе -> skip_existing пропускает загрузку.
    PublishOptions opts;
    opts.publish_url = server.url() + "/legacy/";
    opts.check_url = server.url() + "/simple";
    opts.skip_existing = true;
    opts.token = "tok";
    opts.no_attestations = true;
    opts.skip_signing = true;

    server.clear_uploads();
    auto s1 = publish_files({whl}, opts);
    CHECK(s1.ok());
    CHECK_EQ(s1.skipped.size(), 1u);
    CHECK_EQ(s1.uploaded.size(), 0u);
    CHECK_EQ(server.uploads().size(), 0u); // POST /legacy/ не выполнялся

    // 2. Файл с тем же именем, но другими байтами -> hash mismatch (fail).
    TempDir tmp2;
    WheelBuilder wb_diff("checkpkg", "1.0.0");
    wb_diff.add_package("checkpkg", "X = 999999\nDIFFERENT = True\n");
    auto whl_diff = wb_diff.write_to_dir(tmp2.path);

    auto s2 = publish_files({whl_diff}, opts);
    CHECK(!s2.ok());
    CHECK_EQ(s2.failed.size(), 1u);
    CHECK(s2.failed[0].find("do not match") != std::string::npos);

    // 3. Новая версия, которой нет в индексе -> загружается.
    TempDir tmp3;
    WheelBuilder wb_new("checkpkg", "1.1.0");
    wb_new.add_package("checkpkg", "X = 2\n");
    auto whl_new = wb_new.write_to_dir(tmp3.path);

    server.clear_uploads();
    auto s3 = publish_files({whl_new}, opts);
    CHECK(s3.ok());
    CHECK_EQ(s3.uploaded.size(), 1u);
    CHECK_EQ(server.uploads().size(), 1u);

    (void)dist;
}

} // namespace

int main() {
    test_distribution_file_hashes_and_metadata();
    test_dry_run_validation();
    test_upload_auth_and_multipart();
    test_check_url_skip_existing_and_mismatch();

    if (g_failures == 0) {
        std::cout << "All yv-publish tests passed.\n";
        return 0;
    }
    std::cerr << g_failures << " test(s) failed.\n";
    return 1;
}
