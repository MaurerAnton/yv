// Интеграционный тест Wave 5B: yv-dispatch + yv-resolve-operations + yv-install-operations
// Полный сквозной цикл: MockPyPIServer -> resolve -> install -> SitePackages -> dry-run -> sync.

#include "yv/dispatch.hpp"
#include "yv/install_operations.hpp"
#include "yv/mock_pypi.hpp"
#include "yv/resolve_operations.hpp"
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
    fs::path p = fs::temp_directory_path() / ("yv_ops_ri_" + tag);
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}

static yv::install::Layout make_venv_layout(const fs::path& root) {
    yv::install::Layout layout;
    layout.sys_executable = "/usr/bin/python3";
    layout.python_version = {3, 12};
    layout.os_name = "posix";
    layout.scheme.purelib = root / "lib" / "python3.12" / "site-packages";
    layout.scheme.platlib = layout.scheme.purelib;
    layout.scheme.scripts = root / "bin";
    layout.scheme.data = root;
    layout.scheme.include = root / "include";
    layout.scheme.headers = root / "include";
    fs::create_directories(layout.scheme.purelib);
    fs::create_directories(layout.scheme.scripts);
    return layout;
}

static void test_resolve_and_install_e2e() {
    MockPyPIServer server;
    server.add_package("base-lib", "Base library");
    server.add_package("app-pkg", "Application package");

    WheelBuilder base1("base-lib", "1.0.0");
    base1.add_package("base_lib", "VER = '1.0.0'\n");
    server.add_wheel(base1, ">=3.8");

    WheelBuilder base2("base-lib", "2.0.0");
    base2.add_package("base_lib", "VER = '2.0.0'\n");
    server.add_wheel(base2, ">=3.8");

    WheelBuilder app1("app-pkg", "0.5.0");
    app1.add_package("app_pkg", "import base_lib\n")
        .add_requires_dist("base-lib>=1.0,<2.0")
        .add_console_script("app-run", "app_pkg", "main");
    server.add_wheel(app1, ">=3.8");

    fs::path tmp = make_temp("e2e");
    yv::cache::Cache cache(tmp / "cache");
    yv::dist::IndexLocations locs(
        yv::dist::Index(yv::dist::IndexUrl::parse(server.url() + "/simple/"), false, false, false),
        {}, {}, false);
    yv::client::RegistryClient client(yv::client::BaseClient{}, yv::cache::Cache(tmp / "cache"), locs);

    // Инициализируем BuildDispatch и получаем DistributionDatabase с подключёнными хуками.
    yv::dispatch::BuildDispatchConfig dcfg;
    dcfg.client = &client;
    dcfg.cache = &cache;
    dcfg.index_locations = locs;
    dcfg.link_mode = yv::install::LinkMode::Copy;
    yv::dispatch::BuildDispatch dispatch(dcfg);
    auto db = dispatch.make_distribution_database();

    // 1. Разрешаем зависимости app-pkg -> должен выбрать app-pkg==0.5.0 и base-lib==1.0.0.
    yv::resolve_ops::ResolveRequest rreq;
    rreq.index_locations = locs;
    rreq.resolver_options.universal = false;
    rreq.manifest.requirements.emplace_back(yv::Requirement::parse("app-pkg>=0.5"));

    yv::command_support::Printer printer(yv::command_support::PrinterMode::Default);
    std::ostringstream err_buf;
    auto resolved = yv::resolve_ops::resolve(rreq, *db, printer, err_buf);
    assert(resolved.package_count == 2);
    assert(err_buf.str().find("Resolved 2 packages") != std::string::npos);

    // Проверяем resolve_latest -> base-lib == 2.0.0, app-pkg == 0.5.0.
    auto latest = yv::resolve_ops::resolve_latest(
        {yv::PackageName::parse("base-lib"), yv::PackageName::parse("app-pkg")},
        locs, *db);
    assert(latest.size() == 2);
    assert(latest[0].latest.has_value() && latest[0].latest->to_string() == "2.0.0");
    assert(latest[1].latest.has_value() && latest[1].latest->to_string() == "0.5.0");

    // 2. Dry-run установки не должен модифицировать окружение.
    auto layout = make_venv_layout(tmp / "venv");
    auto sp0 = yv::installer::SitePackages::from_site_packages_dir(layout.scheme.purelib);
    yv::install_ops::InstallRequest ireq;
    ireq.resolution = resolved.graph.to_dist_resolution();
    ireq.link_mode = yv::install::LinkMode::Copy;
    ireq.dry_run = true;
    ireq.report_path = tmp / "dry_report.json";

    std::ostringstream dry_err;
    auto dry_out = yv::install_ops::install(ireq, *db, sp0, layout, cache, printer, dry_err);
    assert(dry_out.dry_run);
    assert(dry_out.changelog.added_count() == 2);
    assert(!fs::exists(layout.scheme.purelib / "app_pkg" / "__init__.py"));
    assert(fs::exists(tmp / "dry_report.json"));

    // 3. Реальная установка в venv.
    ireq.dry_run = false;
    ireq.report_path = tmp / "install_report.json";
    std::ostringstream inst_err;
    auto inst_out = yv::install_ops::install(ireq, *db, sp0, layout, cache, printer, inst_err);
    assert(inst_out.report.ok());
    assert(inst_out.report.installed_count == 2);
    assert(fs::exists(layout.scheme.purelib / "app_pkg" / "__init__.py"));
    assert(fs::exists(layout.scheme.purelib / "base_lib" / "__init__.py"));
    assert(fs::exists(layout.scheme.scripts / "app-run"));

    // 4. Повторная установка -> 0 изменений (audited).
    auto sp1 = yv::installer::SitePackages::from_site_packages_dir(layout.scheme.purelib);
    assert(sp1.has_package("app-pkg"));
    assert(sp1.get_version("base-lib").value_or("") == "1.0.0");
    std::ostringstream noop_err;
    auto noop_out = yv::install_ops::install(ireq, *db, sp1, layout, cache, printer, noop_err);
    assert(noop_out.no_changes());

    // 5. Нативная сборка wheel через BuildDispatch.
    fs::path native_src = tmp / "native_src";
    fs::create_directories(native_src / "src" / "mini_native");
    {
        std::ofstream pf(native_src / "pyproject.toml");
        pf << "[build-system]\nrequires = []\nbuild-backend = \"uv_build\"\n\n"
           << "[project]\nname = \"mini-native\"\nversion = \"0.1.0\"\n";
        std::ofstream py(native_src / "src" / "mini_native" / "__init__.py");
        py << "X = 7\n";
    }
    auto built = dispatch.build_wheel_artifact(native_src, tmp / "dist");
    assert(std::holds_alternative<yv::build_frontend::BuildArtifact>(built));
    assert(fs::exists(std::get<yv::build_frontend::BuildArtifact>(built).path));

    fs::remove_all(tmp);
    std::cout << "  PASS: resolve + install + dispatch e2e\n";
}

int main() {
    std::cout << "=== Operations (Dispatch + Resolve + Install) Test Suite ===\n";
    test_resolve_and_install_e2e();
    std::cout << "=== ALL TESTS PASSED ===\n";
    return 0;
}
