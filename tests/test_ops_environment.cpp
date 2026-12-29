// Интеграционный тест Wave 5B: yv-environment-operations
// Проверка: ProjectEnvironment, ScriptEnvironment (PEP 723), EphemeralEnvironment (--with),
// InstallTargetSpec и sync_environment из uv.lock в реальный venv с запуском python3!

#include "yv/environment_operations.hpp"
#include "yv/lock_operations.hpp"
#include "yv/mock_pypi.hpp"
#include "yv/unix.hpp"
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
    fs::path p = fs::temp_directory_path() / ("yv_ops_env_" + tag);
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}

static void test_project_script_and_sync_environments() {
    auto base_py = yv::python::Interpreter::find_default_python();
    assert(base_py.has_value());

    MockPyPIServer server;
    server.add_package("hello-mod", "Hello module");
    WheelBuilder wb("hello-mod", "1.2.3");
    wb.add_package("hello_mod", "def greet():\n    return 'hello-from-yv'\n");
    server.add_wheel(wb, ">=3.8");

    fs::path tmp = make_temp("full");
    fs::path proj = tmp / "proj";
    fs::create_directories(proj);
    {
        std::ofstream pf(proj / "pyproject.toml");
        pf << "[project]\n"
           << "name = \"env-demo\"\n"
           << "version = \"0.1.0\"\n"
           << "requires-python = \">=3.8\"\n"
           << "dependencies = [\"hello-mod>=1.0\"]\n";
    }

    yv::cache::Cache cache(tmp / "cache");
    yv::dist::IndexLocations locs(
        yv::dist::Index(yv::dist::IndexUrl::parse(server.url() + "/simple/"), false, false, false),
        {}, {}, false);
    yv::client::RegistryClient client(yv::client::BaseClient{}, yv::cache::Cache(tmp / "cache"), locs);
    yv::dist::DistributionDatabase db(client, cache);

    // 1. Блокируем проект в uv.lock.
    auto ws = yv::workspace::Workspace::discover(proj);
    auto target = yv::lock_ops::LockTarget::from_workspace(ws);
    yv::lock_ops::LockRequest lreq;
    lreq.mode = yv::lock_ops::LockMode::Normal;
    lreq.index_locations = locs;
    lreq.resolver_options.universal = false;
    yv::command_support::Printer printer(yv::command_support::PrinterMode::Default);
    std::ostringstream err_buf;
    auto locked = yv::lock_ops::lock(target, lreq, db, printer, err_buf);

    // 2. Инициализируем ProjectEnvironment (`.venv`) и синхронизируем из `uv.lock`.
    auto penv = yv::env_ops::get_or_init_project_environment(ws, *base_py);
    assert(fs::is_directory(penv.root));
    assert(fs::exists(penv.root / "pyvenv.cfg"));

    yv::env_ops::SyncOptions sopts;
    sopts.target.no_install_project = true;
    sopts.link_mode = yv::install::LinkMode::Copy;
    auto sync_out = yv::env_ops::sync_environment(
        locked.lock, penv, sopts, db, cache, printer, err_buf);
    assert(sync_out.report.ok());
    assert(sync_out.report.installed_count == 1);

    // 3. Реально запускаем python из `.venv` и импортируем установленный `hello_mod`!
    auto run = yv::unix_util::run_subprocess(
        {penv.interpreter.sys_executable.string(),
         "-c",
         "import hello_mod; print(hello_mod.greet())"});
    assert(run.ok());
    assert(run.stdout_str.find("hello-from-yv") != std::string::npos);

    // 4. Проверяем ScriptEnvironment для PEP 723 скрипта и EphemeralEnvironment для `--with`.
    fs::path script_path = tmp / "run_me.py";
    {
        std::ofstream sf(script_path);
        sf << "# /// script\n# requires-python = \">=3.8\"\n# dependencies = [\"hello-mod\"]\n# ///\n"
           << "print('ok')\n";
    }
    auto parsed_script = yv::scripts::Pep723Script::from_path(script_path);
    assert(parsed_script.ok() && parsed_script.value().has_value());
    auto senv1 = yv::env_ops::get_or_init_script_environment(*parsed_script.value(), *base_py, cache);
    auto senv2 = yv::env_ops::get_or_init_script_environment(*parsed_script.value(), *base_py, cache);
    assert(senv1.root == senv2.root);
    assert(fs::exists(senv1.root / "pyvenv.cfg"));

    auto eenv1 = yv::env_ops::get_or_init_ephemeral_environment({"hello-mod", "pytest"}, *base_py, cache);
    auto eenv2 = yv::env_ops::get_or_init_ephemeral_environment({"pytest", "hello-mod"}, *base_py, cache);
    assert(eenv1.root == eenv2.root);
    assert(fs::exists(eenv1.root / "pyvenv.cfg"));

    fs::remove_all(tmp);
    std::cout << "  PASS: project/script/ephemeral environments & live python import\n";
}

int main() {
    std::cout << "=== Operations (Environment + Sync) Test Suite ===\n";
    test_project_script_and_sync_environments();
    std::cout << "=== ALL TESTS PASSED ===\n";
    return 0;
}
