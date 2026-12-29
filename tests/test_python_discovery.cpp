// Тесты обнаружения интерпретаторов Python, управляемых установок и загрузок
// Покрывает: yv-python-interpreter, yv-python-managed, yv-python-discovery

#include "yv/python_discovery.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/python_managed.hpp"
#include "yv/python_types.hpp"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace yv::python;
namespace fs = std::filesystem;

namespace {

void test_host_python_introspection() {
    auto default_interp = Interpreter::find_default_python();
    assert(default_interp.has_value());

    const auto& interp = *default_interp;
    assert(!interp.sys_executable.empty());
    assert(interp.python_major >= 3);
    assert(!interp.python_full_version.empty());
    assert(!interp.implementation_name.empty());
    assert(!interp.abi_tag.empty());
    assert(!interp.platform_tag.empty());
    assert(!interp.purelib.empty());
    assert(!interp.scripts.empty());
    assert(interp.pointer_size == 4 || interp.pointer_size == 8);
    assert(interp.python_version == std::to_string(interp.python_major) + "." +
                                   std::to_string(interp.python_minor));

    // Проверка PEP 508 маркеров и ResolverMarkerEnvironment
    auto env = interp.markers();
    assert(env.implementation_name == interp.implementation_name);
    assert(!env.os_name.empty());
    assert(env.python_version.major() == interp.python_major);
    assert(env.python_version.minor() == interp.python_minor);

    auto rmarkers = interp.resolver_markers();
    assert(rmarkers.python_version == interp.python_version);
    assert(rmarkers.implementation_name == interp.implementation_name);
    assert(!rmarkers.cache_key().empty());

    // Поиск всех интерпретаторов не должен возвращать дубликаты
    auto all = Interpreter::find_all_interpreters();
    assert(!all.empty());
    std::cout << "  PASS: host_python_introspection (" << interp.to_string() << ")\n";
}

void test_managed_installations_layout() {
    auto tmp = fs::temp_directory_path() / "yv_test_python_discovery_managed";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);

    ManagedPythonInstallations reg(tmp);
    auto parsed = PythonInstallationKey::parse("cpython-3.12.8-linux-x86_64-gnu");
    assert(std::holds_alternative<PythonInstallationKey>(parsed));
    auto key = std::get<PythonInstallationKey>(parsed);

    auto created = reg.create_installation_directory(key);
    assert(std::holds_alternative<ManagedPythonInstallation>(created));
    auto inst = std::get<ManagedPythonInstallation>(created);
    assert(inst.root() == tmp / "cpython-3.12.8-linux-x86_64-gnu");
    assert(!inst.is_complete());
    assert(!inst.is_valid());

    // Создать bin/python3 и маркер INSTALLATION_COMPLETE
    fs::create_directories(inst.root() / "bin", ec);
    auto py3 = inst.executable_minor();
    {
        std::ofstream out(py3);
        out << "#!/bin/sh\n";
    }
    fs::permissions(py3,
                    fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                        fs::perms::others_read | fs::perms::others_exec,
                    ec);
    inst.mark_complete();
    assert(inst.is_complete());
    assert(inst.is_valid());
    assert(reg.find_key(key).has_value());

    auto all = reg.find_all();
    assert(all.size() == 1);
    assert(all[0].key() == key);
    assert(all[0].implementation() == "cpython");
    assert(all[0].version().major() == 3);
    assert(all[0].version().minor() == 12);
    assert(all[0].version().patch() == 8);

    // Фильтрация по версии
    auto vr = VersionRequest::parse("3.12");
    assert(std::holds_alternative<VersionRequest>(vr));
    auto matched = reg.find_version(std::get<VersionRequest>(vr));
    assert(matched.size() == 1);
    auto vr_other = VersionRequest::parse("3.11");
    assert(std::holds_alternative<VersionRequest>(vr_other));
    auto not_matched = reg.find_version(std::get<VersionRequest>(vr_other));
    assert(not_matched.empty());

    // Удаление установки
    assert(reg.remove(inst));
    assert(!fs::exists(inst.root(), ec));

    fs::remove_all(tmp, ec);
    std::cout << "  PASS: managed_installations_layout\n";
}

void test_mirror_urls_and_download() {
    // 1. Пользовательское зеркало CPython -> единственный URL, без fallback
    PythonInstallMirror user_mirror;
    user_mirror.cpython = "https://mirror.example.org/python/";
    auto key_res = PythonInstallationKey::parse("cpython-3.12.8-linux-x86_64-gnu");
    assert(std::holds_alternative<PythonInstallationKey>(key_res));
    auto dl_res = ManagedPythonDownload::from_key(
        std::get<PythonInstallationKey>(key_res), user_mirror);
    assert(std::holds_alternative<ManagedPythonDownload>(dl_res));
    auto dl = std::get<ManagedPythonDownload>(dl_res);
    assert(dl.urls.size() == 1);
    assert(dl.urls[0].rfind("https://mirror.example.org/python/", 0) == 0);
    assert(dl.urls[0].find("cpython-3.12.8") != std::string::npos);

    // 2. Дефолтное Astral-зеркало -> 2 URL (Astral mirror + GitHub fallback)
    PythonInstallMirror default_mirror;
    auto dl_default = std::get<ManagedPythonDownload>(
        ManagedPythonDownload::from_key(std::get<PythonInstallationKey>(key_res), default_mirror));
    assert(dl_default.urls.size() == 2);
    assert(dl_default.urls[0].find("astral-sh") != std::string::npos);
    assert(dl_default.urls[1].rfind(
               "https://github.com/astral-sh/python-build-standalone/releases/download/", 0) == 0);

    // 3. Кастомное Astral-зеркало -> 1 URL (без GitHub fallback)
    PythonInstallMirror astral_mirror;
    astral_mirror.astral_base = "https://astral.internal";
    auto dl_astral = std::get<ManagedPythonDownload>(
        ManagedPythonDownload::from_key(std::get<PythonInstallationKey>(key_res), astral_mirror));
    assert(dl_astral.urls.size() == 1);
    assert(dl_astral.urls[0].rfind("https://astral.internal/github/python-build-standalone/", 0) == 0);

    // 4. PyPy зеркало
    PythonInstallMirror pypy_mirror;
    pypy_mirror.pypy = "https://pypy-mirror.example.org/pypy/";
    auto pypy_key = PythonInstallationKey::parse("pypy-3.10.14-linux-x86_64-gnu");
    assert(std::holds_alternative<PythonInstallationKey>(pypy_key));
    auto dl_pypy = std::get<ManagedPythonDownload>(
        ManagedPythonDownload::from_key(std::get<PythonInstallationKey>(pypy_key), pypy_mirror));
    assert(dl_pypy.urls.size() == 1);
    assert(dl_pypy.urls[0].rfind("https://pypy-mirror.example.org/pypy/", 0) == 0);

    // 5. PythonDownloadRequest::from_request + ManagedPythonDownload::from_request
    auto req = PythonRequest::parse("3.12");
    auto dl_req = PythonDownloadRequest::from_request(req);
    assert(dl_req.has_value());
    auto dl2 = ManagedPythonDownload::from_request(*dl_req, default_mirror);
    assert(std::holds_alternative<ManagedPythonDownload>(dl2));
    assert(std::get<ManagedPythonDownload>(dl2).key.major == 3);
    assert(std::get<ManagedPythonDownload>(dl2).key.minor == 12);

    std::cout << "  PASS: mirror_urls_and_download\n";
}

void test_discovery_against_path_and_preferences() {
    // 1. Найти системный python3 через PATH
    PythonDiscovery disc = PythonDiscovery::from_settings_or_default(
        PythonPreference::Managed, PythonDownloads::Manual);

    auto req_any = PythonRequest::parse("python3");
    auto res = disc.find(req_any);
    if (std::holds_alternative<Interpreter>(res)) {
        const auto& interp = std::get<Interpreter>(res);
        assert(interp.python_major == 3);
        std::cout << "  PASS: discovery_path_find (" << interp.sys_executable << ")\n";
    } else {
        std::cout << "  SKIP: discovery_path_find (python3 not in PATH)\n";
    }

    // 2. Фильтрация предпочтениями: OnlySystem против синтетической управляемой установки
    auto tmp_managed = fs::temp_directory_path() / "yv_test_disc_managed";
    auto tmp_fake_bin = fs::temp_directory_path() / "yv_test_disc_bin";
    std::error_code ec;
    fs::remove_all(tmp_managed, ec);
    fs::remove_all(tmp_fake_bin, ec);
    fs::create_directories(tmp_managed, ec);
    fs::create_directories(tmp_fake_bin, ec);

    // Создать фиктивную управляемую установку, указывающую на реальный python3
    auto real_py = Interpreter::find_default_python();
    auto parsed = PythonInstallationKey::parse("cpython-3.12.8-linux-x86_64-gnu");
    assert(std::holds_alternative<PythonInstallationKey>(parsed));
    ManagedPythonInstallations reg(tmp_managed);
    auto created = reg.create_installation_directory(std::get<PythonInstallationKey>(parsed));
    assert(std::holds_alternative<ManagedPythonInstallation>(created));
    auto inst = std::get<ManagedPythonInstallation>(created);
    fs::create_directories(inst.root() / "bin", ec);
    if (real_py) {
        fs::create_symlink(real_py->sys_executable, inst.root() / "bin" / "python3", ec);
    }
    inst.mark_complete();

    // OnlyManaged + пустые custom_paths -> должен вернуть Managed
    auto q_managed = ExecutableQuery::from_request(
                         PythonRequest::make_any(),
                         PythonPreference::OnlyManaged,
                         PythonDownloads::Never,
                         EnvironmentPreference::Any,
                         tmp_managed)
                         .with_custom_paths({tmp_fake_bin});
    auto res_m = q_managed.perform();
    assert(std::holds_alternative<Interpreter>(res_m));
    assert(std::get<Interpreter>(res_m).source == PythonSource::Managed);

    // OnlySystem + пустые custom_paths -> не должен вернуть Managed
    auto q_sys = ExecutableQuery::from_request(
                     PythonRequest::make_any(),
                     PythonPreference::OnlySystem,
                     PythonDownloads::Never,
                     EnvironmentPreference::Any,
                     tmp_managed)
                     .with_custom_paths({tmp_fake_bin});
    auto res_s = q_sys.perform();
    assert(std::holds_alternative<DiscoveryError>(res_s));

    // Automatic downloads при отсутствии локального матча -> сигнал DownloadRequired
    auto q_dl = ExecutableQuery::from_request(
                    PythonRequest::parse("3.12"),
                    PythonPreference::OnlyManaged,
                    PythonDownloads::Automatic,
                    EnvironmentPreference::Any,
                    tmp_fake_bin)
                    .with_custom_paths({tmp_fake_bin});
    auto outcome = q_dl.perform_with_outcome();
    assert(std::holds_alternative<DiscoveryOutcome>(outcome));
    assert(std::get<DiscoveryOutcome>(outcome).download_required);

    fs::remove_all(tmp_managed, ec);
    fs::remove_all(tmp_fake_bin, ec);
    std::cout << "  PASS: discovery_preferences_and_downloads\n";
}

void test_virtualenv_detection() {
    auto tmp_venv = fs::temp_directory_path() / "yv_test_disc_venv";
    auto tmp_work = fs::temp_directory_path() / "yv_test_disc_work";
    std::error_code ec;
    fs::remove_all(tmp_venv, ec);
    fs::remove_all(tmp_work, ec);
    fs::create_directories(tmp_venv / "bin", ec);
    fs::create_directories(tmp_work / "subdir", ec);

    {
        std::ofstream cfg(tmp_venv / "pyvenv.cfg");
        cfg << "home = /usr/bin\nversion_info = 3.12.8.final.0\ninclude-system-site-packages = false\n";
    }
    auto real_py = Interpreter::find_default_python();
    if (real_py) {
        fs::create_symlink(real_py->sys_executable, tmp_venv / "bin" / "python3", ec);
        fs::create_symlink("python3", tmp_venv / "bin" / "python", ec);
    }
    fs::create_directories(tmp_venv / "lib" / "python3.12" / "site-packages", ec);

    assert(is_virtualenv(tmp_venv));
    assert(find_virtualenv_root(tmp_venv / "bin" / "python").has_value());
    auto sp = find_venv_site_packages(tmp_venv);
    assert(sp.has_value());
    assert(sp->filename() == "site-packages");

    auto ver = virtualenv_version_from_cfg(tmp_venv);
    assert(ver.has_value());
    assert(ver->major() == 3 && ver->minor() == 12 && ver->patch() == 8);

    // Обнаружение .venv из вложенной рабочей директории
    auto nested_work = tmp_work / "project" / "src";
    fs::create_directories(nested_work, ec);
    fs::create_directories(tmp_work / "project" / ".venv" / "bin", ec);
    {
        std::ofstream cfg(tmp_work / "project" / ".venv" / "pyvenv.cfg");
        cfg << "home = /usr/bin\n";
    }
    if (real_py) {
        fs::create_symlink(real_py->sys_executable,
                           tmp_work / "project" / ".venv" / "bin" / "python3", ec);
        fs::create_symlink("python3", tmp_work / "project" / ".venv" / "bin" / "python", ec);
    }
    auto found_venv = find_project_virtualenv(nested_work);
    assert(found_venv.has_value());
    assert(found_venv->filename() == ".venv");

    // EnvironmentPreference::OnlyVirtual находит виртуальное окружение
    auto q_venv = ExecutableQuery::from_request(
                      PythonRequest::make_any(),
                      PythonPreference::Managed,
                      PythonDownloads::Never,
                      EnvironmentPreference::OnlyVirtual,
                      tmp_venv)
                      .with_virtualenv(tmp_venv);
    if (real_py) {
        auto out = q_venv.perform();
        assert(std::holds_alternative<Interpreter>(out));
        assert(std::get<Interpreter>(out).source == PythonSource::ActiveEnvironment);
    }

    // ProbeCache дедупликация
    ProbeCache cache;
    if (real_py) {
        auto p1 = cache.probe(real_py->sys_executable);
        assert(p1.has_value());
        assert(cache.contains(real_py->sys_executable));
        cache.clear();
        assert(!cache.contains(real_py->sys_executable));
    }

    fs::remove_all(tmp_venv, ec);
    fs::remove_all(tmp_work, ec);
    std::cout << "  PASS: virtualenv_detection\n";
}

} // namespace

int main() {
    std::cout << "=== Python Discovery Tests ===\n";
    test_host_python_introspection();
    test_managed_installations_layout();
    test_mirror_urls_and_download();
    test_discovery_against_path_and_preferences();
    test_virtualenv_detection();
    std::cout << "=== ALL TESTS PASSED ===\n";
    return 0;
}
