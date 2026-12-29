// Интеграционный тест Wave 5B: yv-lock-operations + yv-audit-operations
// Проверка: discover_lock_target -> lock (Normal/Check/Frozen/DryRun) -> diff -> audit (Text/JSON/SARIF + ignore).

#include "yv/audit_operations.hpp"
#include "yv/lock_operations.hpp"
#include "yv/mock_pypi.hpp"
#include "yv/wheel_builder.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace fs = std::filesystem;
using yv::test_util::MockPyPIServer;
using yv::test_util::WheelBuilder;

static fs::path make_temp(const std::string& tag) {
    fs::path p = fs::temp_directory_path() / ("yv_ops_la_" + tag);
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}

static void test_lock_and_audit_ops() {
    MockPyPIServer server;
    server.add_package("lib-a", "Library A");
    WheelBuilder wb1("lib-a", "1.0.0");
    wb1.add_package("lib_a", "V = 1\n");
    server.add_wheel(wb1, ">=3.8");

    fs::path tmp = make_temp("lock_audit");
    fs::path proj = tmp / "myproj";
    fs::create_directories(proj);
    {
        std::ofstream pf(proj / "pyproject.toml");
        pf << "[project]\n"
           << "name = \"myproj\"\n"
           << "version = \"0.1.0\"\n"
           << "requires-python = \">=3.8\"\n"
           << "dependencies = [\"lib-a>=1.0\"]\n";
    }

    yv::cache::Cache cache(tmp / "cache");
    yv::dist::IndexLocations locs(
        yv::dist::Index(yv::dist::IndexUrl::parse(server.url() + "/simple/"), false, false, false),
        {}, {}, false);
    yv::client::RegistryClient client(yv::client::BaseClient{}, yv::cache::Cache(tmp / "cache"), locs);
    yv::dist::DistributionDatabase db(client, cache);

    // 1. Обнаружение воркспейса и создание `uv.lock` в режиме Normal.
    auto target = yv::lock_ops::discover_lock_target(proj);
    assert(target.kind == yv::lock_ops::LockTarget::Kind::Workspace);
    assert(target.lock_path == proj / "uv.lock");

    yv::lock_ops::LockRequest lreq;
    lreq.mode = yv::lock_ops::LockMode::Normal;
    lreq.index_locations = locs;
    lreq.resolver_options.universal = false;

    yv::command_support::Printer printer(yv::command_support::PrinterMode::Default);
    std::ostringstream err_buf;
    auto locked = yv::lock_ops::lock(target, lreq, db, printer, err_buf);
    assert(locked.updated);
    assert(fs::exists(proj / "uv.lock"));
    assert(locked.lock.find_package("lib-a") != nullptr);
    assert(locked.lock.find_package("lib-a")->version == "1.0.0");

    // 2. Повторный вызов в режиме Check и Frozen должен пройти без ошибок.
    lreq.mode = yv::lock_ops::LockMode::Check;
    auto checked = yv::lock_ops::lock(target, lreq, db, printer, err_buf);
    assert(!checked.updated);

    lreq.mode = yv::lock_ops::LockMode::Frozen;
    auto frozen = yv::lock_ops::lock(target, lreq, db, printer, err_buf);
    assert(frozen.lock.find_package("lib-a") != nullptr);

    // 3. Добавляем новую версию lib-a==1.1.0, но без --upgrade preferences должны удержать 1.0.0!
    WheelBuilder wb2("lib-a", "1.1.0");
    wb2.add_package("lib_a", "V = 2\n");
    server.add_wheel(wb2, ">=3.8");

    lreq.mode = yv::lock_ops::LockMode::Normal;
    lreq.upgrade_all = false;
    auto pinned_again = yv::lock_ops::lock(target, lreq, db, printer, err_buf);
    assert(pinned_again.lock.find_package("lib-a")->version == "1.0.0");

    // С --upgrade в режиме DryRun видим diff 1.0.0 -> 1.1.0, но на диске остаётся 1.0.0.
    lreq.mode = yv::lock_ops::LockMode::DryRun;
    lreq.upgrade_all = true;
    auto dry_up = yv::lock_ops::lock(target, lreq, db, printer, err_buf);
    assert(!dry_up.updated);
    assert(!dry_up.diff.empty());
    assert(dry_up.lock.find_package("lib-a")->version == "1.1.0");
    assert(yv::lock::read_lock_file(proj / "uv.lock").find_package("lib-a")->version == "1.0.0");

    // 4. Аудит lock-файла через мок-транспорт OSV (без сети) + проверка --ignore и форматов.
    yv::audit_ops::AuditOptions aopts;
    aopts.artifact_path = proj / "uv.lock";
    aopts.root_dir = proj;
    aopts.use_cache = false;
    aopts.custom_transport = [](const std::string& method,
                                const std::string& url,
                                const std::optional<std::string>&,
                                std::vector<std::string>&) -> std::string {
        if (method == "POST" && url.find("querybatch") != std::string::npos) {
            return R"({"results":[{"vulns":[{"id":"PYSEC-2026-42"}]},{}]})";
        }
        if (url.find("PYSEC-2026-42") != std::string::npos) {
            return R"({
                "id": "PYSEC-2026-42",
                "modified": "2026-01-01T00:00:00Z",
                "summary": "Test vulnerability in lib-a",
                "affected": [{"package": {"name": "lib-a", "ecosystem": "PyPI"},
                              "ranges": [{"type": "ECOSYSTEM", "events": [{"fixed": "1.1.0"}]}]}]
            })";
        }
        return "{}";
    };

    auto audit_res = yv::audit_ops::audit_lock(locked.lock, aopts, cache);
    assert(audit_res.has_vulnerabilities());
    assert(audit_res.exit_status == yv::command_support::ExitStatus::Failure);

    // Проверяем рендер Text, JSON и SARIF.
    for (auto fmt : {yv::audit::AuditOutputFormat::Text,
                     yv::audit::AuditOutputFormat::Json,
                     yv::audit::AuditOutputFormat::Sarif}) {
        aopts.output_format = fmt;
        std::ostringstream out_s, err_s;
        auto status = yv::audit_ops::render_audit_outcome(audit_res, aopts, printer, out_s, err_s);
        assert(status == yv::command_support::ExitStatus::Failure);
        assert(out_s.str().find("PYSEC-2026-42") != std::string::npos);
    }

    // Игнорирование уязвимости переводит аудит в ExitStatus::Success.
    aopts.ignore = {yv::audit::VulnerabilityID("PYSEC-2026-42")};
    auto ignored_res = yv::audit_ops::audit_lock(locked.lock, aopts, cache);
    assert(!ignored_res.has_vulnerabilities());
    assert(ignored_res.exit_status == yv::command_support::ExitStatus::Success);
    assert(ignored_res.matched_ignores.size() == 1);

    fs::remove_all(tmp);
    std::cout << "  PASS: lock + audit operations\n";
}

int main() {
    std::cout << "=== Operations (Lock + Audit) Test Suite ===\n";
    test_lock_and_audit_ops();
    std::cout << "=== ALL TESTS PASSED ===\n";
    return 0;
}
