#include "yv/installer.hpp"
#include "yv/install_wheel.hpp"
#include "yv/wheel_builder.hpp"
#include "yv/types.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace yv::installer;
namespace fs = std::filesystem;

namespace {

// Создать Layout временного окружения (venv/site-packages/bin).
yv::install::Layout make_temp_layout(const fs::path& venv_root) {
    fs::create_directories(venv_root / "lib" / "python3.12" / "site-packages");
    fs::create_directories(venv_root / "bin");
    yv::install::Layout layout;
    layout.python_version = {3, 12};
    layout.os_name = "posix";
    layout.scheme.purelib = venv_root / "lib" / "python3.12" / "site-packages";
    layout.scheme.platlib = venv_root / "lib" / "python3.12" / "site-packages";
    layout.scheme.scripts = venv_root / "bin";
    layout.scheme.data = venv_root;
    layout.scheme.headers = venv_root / "include";
    return layout;
}

// Собрать RegistryBuiltWheel для теста Planner::build.
yv::dist::BuiltDist make_registry_wheel_dist(const std::string& name,
                                             const std::string& version) {
    yv::dist::RegistryBuiltWheel w;
    w.filename = name + "-" + version + "-py3-none-any.whl";
    w.file = std::make_shared<yv::dist::File>(w.filename, 128, "abc123");
    w.version = yv::Version::parse(version);
    auto parsed = yv::filename::WheelFilename::parse(w.filename);
    if (auto* pf = std::get_if<yv::filename::WheelFilename>(&parsed); pf != nullptr) {
        w.parsed_filename = *pf;
    }
    return yv::dist::BuiltDist::registry(
        {w},
        std::nullopt);
}

} // namespace

// ============================================================================
// 1. Базовые тесты SitePackages (совместимость со старым API)
// ============================================================================

void test_site_packages_empty() {
    SitePackages sp("/nonexistent/path");
    assert(sp.size() == 0);
    assert(sp.is_empty());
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
    assert(sp.len() == 1);
    std::cout << "  PASS: site packages add" << std::endl;
}

void test_site_packages_remove() {
    SitePackages sp("/tmp/test");
    sp.add_package("scipy", "1.11.0", "/tmp/scipy.dist-info");
    sp.remove_package("scipy");
    assert(!sp.has_package("scipy"));
    assert(sp.is_empty());
    std::cout << "  PASS: site packages remove" << std::endl;
}

// ============================================================================
// 2. Обратная совместимость Planner::plan и satisfies
// ============================================================================

void test_planner_legacy_install() {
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
    std::cout << "  PASS: planner legacy install (" << plan.to_install.size() << " packages)" << std::endl;
}

void test_planner_legacy_uninstall() {
    SitePackages sp("/tmp/test");
    sp.add_package("old-pkg", "0.1.0", "/tmp/old.dist-info");
    std::vector<std::string> reqs = {"numpy"};
    auto plan = Planner::plan(sp, reqs);
    bool has_old = false;
    for (auto& p : plan.to_uninstall) {
        if (p == "old-pkg") has_old = true;
    }
    assert(has_old);
    std::cout << "  PASS: planner legacy uninstall" << std::endl;
}

void test_satisfies_compat() {
    SitePackages sp("/tmp/test");
    sp.add_package("numpy", "1.26.0", "/tmp/numpy.dist-info");
    auto ok = sp.satisfies({"numpy"}, {});
    assert(ok.satisfied && ok.is_fresh());
    assert(ok.missing.empty());

    auto bad_ver = sp.satisfies({"numpy>=2.0"}, {});
    assert(!bad_ver.satisfied && bad_ver.is_unsatisfied());
    assert(!bad_ver.conflicts.empty());

    auto missing = sp.satisfies({"nonexistent-pkg"}, {});
    assert(!missing.satisfied && missing.is_unsatisfied());
    assert(!missing.missing.empty());

    // Ограничение (constraints): конфликт версии
    auto con_bad = sp.satisfies({"numpy"}, {"numpy<1.20"});
    assert(!con_bad.satisfied);
    assert(!con_bad.conflicts.empty());
    std::cout << "  PASS: satisfies + constraints" << std::endl;
}

// ============================================================================
// 3. Совместимый WheelInstaller и парсинг имени
// ============================================================================

void test_wheel_install_legacy() {
    auto wn = yv::install::WheelName::parse("pip-26.1.1-py3-none-any.whl");
    assert(wn.has_value());
    assert(wn->distribution == "pip");
    assert(wn->version == "26.1.1");
    assert(wn->python_tag == "py3");
    assert(wn->platform_tag == "any");
    std::cout << "  PASS: wheel name parse" << std::endl;
}

// ============================================================================
// 4. Полный цикл: WheelBuilder -> параллельный Installer -> SitePackages ->
//    diagnostics (pip check) -> Planner::build -> удаление лишних
// ============================================================================

void test_full_install_diagnostics_and_plan() {
    const fs::path root = fs::temp_directory_path() / "yv_test_installer_full";
    std::error_code ec;
    fs::remove_all(root, ec);
    auto layout = make_temp_layout(root / "venv");
    const fs::path sp_dir = layout.scheme.purelib;

    // Собираем три wheel: dep-lib (1.2.0), app-one (1.0.0, требует dep-lib>=1.0) и extra-old (0.5.0)
    auto dep_whl = yv::test_util::WheelBuilder("dep-lib", "1.2.0")
                       .add_package("dep_lib", "VERSION = '1.2.0'\n")
                       .write_to_dir(root / "wheels");
    auto app_whl = yv::test_util::WheelBuilder("app-one", "1.0.0")
                       .add_package("app_one", "VALUE = 42\n")
                       .add_requires_dist("dep-lib>=1.0")
                       .write_to_dir(root / "wheels");
    auto old_whl = yv::test_util::WheelBuilder("extra-old", "0.5.0")
                       .add_package("extra_old", "OLD = True\n")
                       .write_to_dir(root / "wheels");

    // Параллельная установка всех трёх через Installer
    InstallConfig cfg;
    cfg.link_mode = yv::install::LinkMode::Copy;
    cfg.generate_scripts = true;
    cfg.num_threads = 2;
    int progress_events = 0;
    cfg.progress = [&](const InstallEvent&) { ++progress_events; };

    Installer installer(layout, cfg);
    Plan initial_plan;
    initial_plan.cached.push_back(yv::dist::CachedDist::registry(
        "dep-lib", yv::Version::parse("1.2.0"), dep_whl));
    initial_plan.cached.push_back(yv::dist::CachedDist::registry(
        "app-one", yv::Version::parse("1.0.0"), app_whl));
    initial_plan.cached.push_back(yv::dist::CachedDist::registry(
        "extra-old", yv::Version::parse("0.5.0"), old_whl));

    auto report = installer.execute(initial_plan);
    assert(report.ok());
    assert(report.installed_count == 3);
    assert(report.failed_count == 0);
    assert(progress_events >= 6); // Installing + Installed для каждого

    // Сканируем окружение через SitePackages::from_environment
    auto sp = SitePackages::from_environment(root / "venv");
    assert(sp.size() == 3);
    assert(sp.has_package("dep-lib"));
    assert(sp.get_version("app-one").value_or("") == "1.0.0");
    assert(sp.get_packages("extra-old").size() == 1);

    // Проверка diagnostics(): согласованное окружение не имеет ошибок
    auto env = yv::MarkerEnvironment::current();
    auto diags = sp.diagnostics(env);
    assert(diags.empty());

    // Planner::build: все 3 пакета уже установлены как нужно -> no_changes
    yv::dist::Resolution res;
    res.add_distribution(yv::dist::PackageId("dep-lib", "1.2.0"),
                         yv::dist::Dist(make_registry_wheel_dist("dep-lib", "1.2.0")));
    res.add_distribution(yv::dist::PackageId("app-one", "1.0.0"),
                         yv::dist::Dist(make_registry_wheel_dist("app-one", "1.0.0")));
    res.add_distribution(yv::dist::PackageId("extra-old", "0.5.0"),
                         yv::dist::Dist(make_registry_wheel_dist("extra-old", "0.5.0")));

    auto noop_plan = Planner::build(res, sp);
    assert(noop_plan.no_changes());
    assert(noop_plan.cached.empty());
    assert(noop_plan.remote.empty());
    assert(noop_plan.reinstalls.empty());
    assert(noop_plan.extraneous.empty());

    // Planner::build: убираем extra-old и обновляем app-one до 1.1.0 + новый пакет
    yv::dist::Resolution sync_res;
    sync_res.add_distribution(yv::dist::PackageId("dep-lib", "1.2.0"),
                              yv::dist::Dist(make_registry_wheel_dist("dep-lib", "1.2.0")));
    sync_res.add_distribution(yv::dist::PackageId("app-one", "1.1.0"),
                              yv::dist::Dist(make_registry_wheel_dist("app-one", "1.1.0")));
    sync_res.add_distribution(yv::dist::PackageId("new-pkg", "2.0.0"),
                              yv::dist::Dist(make_registry_wheel_dist("new-pkg", "2.0.0")));

    auto sync_plan = Planner::build(sync_res, sp);
    assert(sync_plan.extraneous.size() == 1);
    assert(sync_plan.extraneous[0].name() == "extra-old");
    assert(sync_plan.reinstalls.size() == 1);
    assert(sync_plan.reinstalls[0].name() == "app-one");
    assert(sync_plan.remote.size() == 2); // app-one 1.1.0 + new-pkg 2.0.0

    // Выполняем удаление extraneous через Installer::execute (cached пуст здесь)
    report = installer.execute(sync_plan);
    assert(report.ok());
    assert(report.uninstalled_count == 2); // app-one (reinstall) + extra-old (extraneous)

    auto sp_after = SitePackages::from_environment(root / "venv");
    assert(!sp_after.has_package("extra-old"));
    assert(!sp_after.has_package("app-one"));
    assert(sp_after.has_package("dep-lib"));

    // Теперь ломаем окружение: устанавливаем только app-one 1.0.0 без dep-lib
    auto broken_whl = yv::test_util::WheelBuilder("broken-app", "2.0.0")
                          .add_package("broken_app", "X = 1\n")
                          .add_requires_dist("ghost-dep>=1.0")
                          .add_requires_dist("dep-lib>=5.0")
                          .write_to_dir(root / "wheels");
    auto r_broken = installer.install_wheel_file(
        broken_whl, "broken-app", "2.0.0");
    assert(r_broken.ok());
    assert(r_broken.installed_count == 1);

    auto sp_broken = SitePackages::from_environment(root / "venv");
    auto broken_diags = sp_broken.diagnostics(env);
    // Ожидаем 2 диагностики: MissingDependency ghost-dep и IncompatibleDependency dep-lib>=5.0
    assert(broken_diags.size() == 2);
    bool saw_missing = false, saw_incompat = false;
    for (const auto& d : broken_diags) {
        if (d.kind == SitePackagesDiagnostic::Kind::MissingDependency &&
            d.requirement.find("ghost-dep") != std::string::npos) {
            saw_missing = true;
        }
        if (d.kind == SitePackagesDiagnostic::Kind::IncompatibleDependency &&
            d.requirement.find("dep-lib") != std::string::npos) {
            saw_incompat = true;
        }
    }
    assert(saw_missing && saw_incompat);

    // Проверка reinstalls при --reinstall
    yv::configuration::Reinstall reinstall_all = yv::configuration::Reinstall::all();
    auto reinstall_plan = Planner::build(sync_res, sp, reinstall_all);
    assert(!reinstall_plan.reinstalls.empty());

    fs::remove_all(root, ec);
    std::cout << "  PASS: full install, SitePackages scan, diagnostics (pip check), Planner::build, uninstall"
              << std::endl;
}

// ============================================================================
// 5. InFlight: дедупликация параллельных загрузок
// ============================================================================

void test_inflight_deduplication() {
    yv::types::InFlight inflight;
    yv::dist::DistributionId id("demo", "1.0.0", "https://example.com/demo-1.0.0.whl");

    int executions = 0;
    std::mutex mtx;
    std::thread t1([&]() {
        auto r = inflight.download_once(id, [&]() {
            std::lock_guard<std::mutex> lk(mtx);
            ++executions;
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            return yv::types::InFlightResult::success(
                yv::dist::CachedDist::registry("demo", yv::Version::parse("1.0.0"), "/tmp/demo.whl"));
        });
        assert(r.ok && r.dist.has_value());
    });

    // Даём первому потоку зарегистрировать ключ
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    auto r2 = inflight.download_once(id, [&]() {
        {
            std::lock_guard<std::mutex> lk(mtx);
            ++executions;
        }
        return yv::types::InFlightResult::success(
            yv::dist::CachedDist::registry("demo", yv::Version::parse("1.0.0"), "/tmp/demo.whl"));
    });
    t1.join();
    assert(r2.ok && r2.dist.has_value());
    assert(executions == 1);

    // BuildIsolation и BuildStack
    auto iso = yv::types::BuildIsolation::isolated();
    auto shared = yv::types::BuildIsolation::shared();
    auto shared_pkg = yv::types::BuildIsolation::shared_package(
        {yv::PackageName::parse("setuptools")});
    assert(iso.is_isolated() && !iso.includes(yv::PackageName::parse("setuptools")));
    assert(shared.is_shared() && shared.includes(yv::PackageName::parse("setuptools")));
    assert(shared_pkg.includes(yv::PackageName::parse("setuptools")));
    assert(!shared_pkg.includes(yv::PackageName::parse("wheel")));

    yv::types::BuildStack stack;
    assert(stack.push(id));
    assert(stack.contains(id));
    assert(!stack.push(id));
    stack.pop(id);
    assert(!stack.contains(id));
    std::cout << "  PASS: InFlight deduplication, BuildIsolation, BuildStack" << std::endl;
}

int main() {
    std::cout << "=== Installer Test Suite ===" << std::endl;
    test_site_packages_empty();
    test_site_packages_add();
    test_site_packages_remove();
    test_planner_legacy_install();
    test_planner_legacy_uninstall();
    test_satisfies_compat();
    test_wheel_install_legacy();
    test_full_install_diagnostics_and_plan();
    test_inflight_deduplication();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
