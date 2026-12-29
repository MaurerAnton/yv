// Модульные тесты для yv-virtualenv (C++20)
// Проверяют паритет с astral-sh/uv 0.14.0 и реальное создание/запуск venv.

#include "yv/virtualenv.hpp"
#include "yv/fs.hpp"
#include "yv/unix.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace yv::virtualenv;

namespace {

std::string read_file_str(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

bool file_contains(const fs::path& p, std::string_view needle) {
    std::string content = read_file_str(p);
    return content.find(std::string(needle)) != std::string::npos;
}

std::string trim_str(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) {
        s.pop_back();
    }
    std::size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) {
        ++start;
    }
    return s.substr(start);
}

void test_prompt_and_on_existing() {
    auto p_default = Prompt::from_args(std::nullopt);
    assert(p_default.kind == Prompt::Kind::None);
    assert(!p_default.resolve().has_value());

    auto p_cwd = Prompt::from_args(".");
    assert(p_cwd.kind == Prompt::Kind::CurrentDirectoryName);
    auto resolved_cwd = p_cwd.resolve();
    assert(resolved_cwd.has_value() && !resolved_cwd->empty());
    assert(*resolved_cwd == yv::fs_util::current_dir().filename().string());

    auto p_static = Prompt::from_args("my-custom-env");
    assert(p_static.kind == Prompt::Kind::StaticText);
    assert(p_static.resolve().has_value() && *p_static.resolve() == "my-custom-env");

    auto ex_allow = OnExisting::from_args(true, false, false);
    assert(ex_allow.kind == OnExisting::Kind::Allow);
    auto ex_clear = OnExisting::from_args(false, true, false, ClearNonVirtualenv::Error);
    assert(ex_clear.kind == OnExisting::Kind::Remove);
    assert(ex_clear.reason.kind == RemovalReason::Kind::UserRequest);
    assert(ex_clear.reason.clear_non_virtualenv == ClearNonVirtualenv::Error);
    auto ex_noclear = OnExisting::from_args(false, false, true);
    assert(ex_noclear.kind == OnExisting::Kind::Fail);
    auto ex_prompt = OnExisting::from_args(false, false, false);
    assert(ex_prompt.kind == OnExisting::Kind::Prompt);

    std::cout << "  PASS: Prompt & OnExisting" << std::endl;
}

void test_pyvenv_cfg_parse_write() {
    const std::string raw =
        "# comment line\n"
        "home = /usr/bin\n"
        "implementation = CPython\n"
        "uv = 0.14.0\n"
        "yv = 0.14.0\n"
        "version_info = 3.11.6\n"
        "python-version = 3.11\n"
        "include-system-site-packages = true\n"
        "relocatable = true\n"
        "prompt = custom_env\n"
        "base-prefix = /usr\n"
        "base-exec-prefix = /usr\n"
        "base-executable = /usr/bin/python3.11\n"
        "custom-key = custom-val\n";

    PyVenvConfiguration cfg = PyVenvConfiguration::parse(raw);
    assert(cfg.home.has_value() && *cfg.home == "/usr/bin");
    assert(cfg.implementation.has_value() && *cfg.implementation == "CPython");
    assert(cfg.uv.has_value() && *cfg.uv == "0.14.0");
    assert(cfg.yv.has_value() && *cfg.yv == "0.14.0");
    assert(cfg.version_info.has_value() && *cfg.version_info == "3.11.6");
    assert(cfg.python_version.has_value() && *cfg.python_version == "3.11");
    assert(cfg.include_system_site_packages.has_value() && *cfg.include_system_site_packages == true);
    assert(cfg.relocatable.has_value() && *cfg.relocatable == true);
    assert(cfg.prompt.has_value() && *cfg.prompt == "custom_env");
    assert(cfg.base_prefix.has_value() && *cfg.base_prefix == "/usr");
    assert(cfg.base_exec_prefix.has_value() && *cfg.base_exec_prefix == "/usr");
    assert(cfg.base_executable.has_value() && *cfg.base_executable == "/usr/bin/python3.11");
    assert(cfg.get("base-prefix") == std::optional<std::string>("/usr"));
    assert(cfg.get("custom-key") == std::optional<std::string>("custom-val"));

    std::string serialized = cfg.to_string();
    PyVenvConfiguration reparsed = PyVenvConfiguration::parse(serialized);
    assert(reparsed == cfg);

    // Совместимость старых имён ключей (подчёркивания и venvlauncher_command)
    const std::string old_style =
        "home = /usr/bin\n"
        "version_info = 3.9.18\n"
        "include_system_site_packages = false\n"
        "venvlauncher_command = /opt/py/graalpy.exe\n";
    PyVenvConfiguration old_cfg = PyVenvConfiguration::parse(old_style);
    assert(old_cfg.version_info.has_value() && *old_cfg.version_info == "3.9.18");
    assert(old_cfg.include_system_site_packages.has_value() && *old_cfg.include_system_site_packages == false);
    assert(old_cfg.venvlauncher_command.has_value() && *old_cfg.venvlauncher_command == "/opt/py/graalpy.exe");

    std::cout << "  PASS: PyVenvConfiguration parse/write/roundtrip" << std::endl;
}

void test_template_and_helpers() {
    std::string rendered = render_template(
        "RELOC={{ RELOCATABLE }} DIR='{{ VIRTUAL_ENV_DIR }}' UNKNOWN={{ KEEP_ME }}",
        {{"RELOCATABLE", "true"}, {"VIRTUAL_ENV_DIR", "/tmp/venv"}});
    assert(rendered == "RELOC=true DIR='/tmp/venv' UNKNOWN={{ KEEP_ME }}");

    assert(install_distutils_patch(3, 9) == true);
    assert(install_distutils_patch(3, 10) == false);
    assert(install_distutils_patch(3, 12) == false);

    std::cout << "  PASS: render_template & install_distutils_patch" << std::endl;
}

void test_relocatable_and_activate_rendering() {
    fs::path venv_dir = "/tmp/my-venv";
    fs::path scripts = venv_dir / "bin";
    fs::path purelib = venv_dir / "lib" / "python3.11" / "site-packages";

    // Non-relocatable bash activate
    std::string bash_rel = generate_activate_script_by_name(
        "activate", venv_dir, purelib, purelib, scripts,
        std::string("my-prompt"), false, Platform::Linux);
    assert(bash_rel.find("VIRTUAL_ENV_PROMPT=\"my-prompt\"") != std::string::npos);
    assert(bash_rel.find("VIRTUAL_ENV='/tmp/my-venv'") != std::string::npos);
    assert(bash_rel.find("\"false\" = \"true\"") != std::string::npos);
    assert(bash_rel.find("PATH=\"$VIRTUAL_ENV/bin:$PATH\"") != std::string::npos);

    // Проверка activate_this.py с относительным путём site-packages
    std::string activate_this = generate_activate_script_by_name(
        "activate_this.py", venv_dir, purelib, purelib, scripts,
        std::string("my-prompt"), false, Platform::Linux);
    assert(activate_this.find("lib/python3.11/site-packages") != std::string::npos);

    // Relocatable bash activate
    std::string bash_reloc = generate_activate_script_by_name(
        "activate", venv_dir, purelib, purelib, scripts,
        std::nullopt, true, Platform::Linux);
    assert(bash_reloc.find("realpath -- \"$SCRIPT_PATH\"") != std::string::npos);
    assert(bash_reloc.find("\"true\" = \"true\"") != std::string::npos);

    // Relocatable fish / nu / bat
    std::string fish_reloc = generate_activate_script_by_name(
        "activate.fish", venv_dir, purelib, purelib, scripts,
        std::string("fishp"), true, Platform::Linux);
    assert(fish_reloc.find("(status -f)") != std::string::npos);
    assert(fish_reloc.find("realpath") != std::string::npos);
    assert(fish_reloc.find("set -gx VIRTUAL_ENV_PROMPT 'fishp'") != std::string::npos);

    std::string nu_reloc = generate_activate_script_by_name(
        "activate.nu", venv_dir, purelib, purelib, scripts,
        std::string("nup"), true, Platform::Linux);
    assert(nu_reloc.find("(path self | path dirname | path dirname)") != std::string::npos);

    std::string bat_reloc = generate_activate_script_by_name(
        "activate.bat", venv_dir, purelib, purelib, scripts,
        std::string("winp"), true, Platform::Windows);
    assert(bat_reloc.find("%~dp0..") != std::string::npos);

    // XSH escape prompt
    std::string xsh = generate_activate_script_by_name(
        "activate.xsh", venv_dir, purelib, purelib, scripts,
        std::string("xsh-prompt"), false, Platform::Linux);
    assert(xsh.find("b\"xsh-prompt\".decode(\"utf-8\")") != std::string::npos);

    std::cout << "  PASS: activate script rendering & relocatable" << std::endl;
}

void test_exists_false() {
    assert(!exists("/tmp/nonexistent-venv-12345"));
    std::cout << "  PASS: nonexistent returns false" << std::endl;
}

void test_create_full_venv() {
    // Проверяем, что хост имеет python3
    auto py3 = yv::fs_util::which("python3");
    if (!py3.has_value()) {
        std::cout << "  SKIP: no host python3 available" << std::endl;
        return;
    }

    yv::fs_util::TempDir tmp("yv-venv-test-");
    fs::path venv_path = tmp.path() / "demo-venv";

    VenvCreateOptions opts;
    opts.location = venv_path;
    opts.python_executable = *py3;
    opts.prompt = Prompt::static_text("demo-prompt");
    opts.system_site_packages = true;
    opts.on_existing = OnExisting::fail();

    VirtualEnvironment venv = create_venv(opts);

    // 1. Базовая структура
    assert(fs::exists(venv_path));
    assert(venv.root() == venv_path);
    assert(venv.pyvenv_cfg() == venv_path / "pyvenv.cfg");
    assert(fs::is_regular_file(venv.pyvenv_cfg()));
    assert(fs::is_directory(venv.scripts()));
    assert(fs::is_directory(venv.site_packages()));

    // 2. .gitignore и CACHEDIR.TAG
    assert(fs::is_regular_file(venv_path / ".gitignore"));
    assert(read_file_str(venv_path / ".gitignore") == "*");
    assert(yv::fs_util::has_cachedir_tag(venv_path));

    // 3. pyvenv.cfg содержимое
    auto cfg = venv.read_pyvenv_cfg();
    assert(cfg.has_value());
    assert(cfg->home.has_value() && !cfg->home->empty());
    assert(cfg->implementation.has_value() && !cfg->implementation->empty());
    assert(cfg->uv.has_value() && *cfg->uv == "0.14.0");
    assert(cfg->version_info.has_value() && !cfg->version_info->empty());
    assert(cfg->python_version.has_value() && !cfg->python_version->empty());
    assert(cfg->include_system_site_packages.has_value() && *cfg->include_system_site_packages == true);
    assert(cfg->prompt.has_value() && *cfg->prompt == "demo-prompt");

    // 4. Скрипты активации
    const std::vector<std::string> prompt_scripts = {
        "activate", "activate.csh", "activate.fish", "activate.nu", "activate.xsh",
        "activate.ps1", "activate.bat"
    };
    const std::vector<std::string> auxiliary_scripts = {
        "deactivate.bat", "pydoc.bat", "activate_this.py"
    };
    for (const auto& s : prompt_scripts) {
        fs::path sp = venv.scripts() / s;
        assert(fs::is_regular_file(sp));
        assert(file_contains(sp, "demo-prompt"));
    }
    for (const auto& s : auxiliary_scripts) {
        fs::path sp = venv.scripts() / s;
        assert(fs::is_regular_file(sp));
    }
    // Проверка отсутствия неразрешённых плейсхолдеров
    assert(!file_contains(venv.scripts() / "activate", "{{ "));
    assert(!file_contains(venv.scripts() / "activate.fish", "{{ "));
    assert(!file_contains(venv.scripts() / "activate.ps1", "{{ "));

    // 5. Симлинки Python executables
    assert(fs::exists(venv.scripts() / "python"));
    assert(fs::is_symlink(venv.scripts() / "python"));
    assert(fs::exists(venv.scripts() / "python3"));
    assert(fs::is_symlink(venv.scripts() / "python3"));
    assert(fs::read_symlink(venv.scripts() / "python3") == fs::path("python"));
    auto pp = python_path(venv_path);
    assert(pp.has_value());
    auto ver = venv_version(venv_path);
    assert(ver.has_value() && !ver->empty());

    // 6. Запуск bin/python3 внутри venv и проверка sys.prefix
    const fs::path venv_python = venv.scripts() / "python3";
    auto proc = yv::unix_util::run_subprocess(
        {venv_python.string(), "-c", "import sys; print(sys.prefix)"});
    assert(proc.ok());
    std::string reported_prefix = trim_str(proc.stdout_str);
    assert(fs::path(reported_prefix) == fs::canonical(venv_path));

    std::cout << "  PASS: full venv creation, pyvenv.cfg, activate scripts, python execution" << std::endl;
}

void test_relocatable_clear_and_on_existing() {
    auto py3 = yv::fs_util::which("python3");
    if (!py3.has_value()) {
        return;
    }

    yv::fs_util::TempDir tmp("yv-venv-reloc-");
    fs::path venv_path = tmp.path() / "reloc-venv";

    // 1. Релокируемое окружение
    VenvCreateOptions reloc_opts;
    reloc_opts.location = venv_path;
    reloc_opts.python_executable = *py3;
    reloc_opts.relocatable = true;
    reloc_opts.on_existing = OnExisting::fail();
    auto reloc_venv = create_venv(reloc_opts);

    auto cfg = reloc_venv.read_pyvenv_cfg();
    assert(cfg.has_value() && cfg->relocatable.has_value() && *cfg->relocatable == true);
    // activate.csh должен быть пропущен при --relocatable
    assert(!fs::exists(reloc_venv.scripts() / "activate.csh"));
    assert(fs::is_regular_file(reloc_venv.scripts() / "activate"));
    assert(file_contains(reloc_venv.scripts() / "activate", "realpath -- \"$SCRIPT_PATH\""));

    // 2. OnExisting::Fail на существующем каталоге
    bool threw_exists = false;
    try {
        create_venv(reloc_opts);
    } catch (const VirtualenvError& e) {
        threw_exists = (e.kind == ErrorKind::Exists);
    }
    assert(threw_exists);

    // 3. OnExisting::Allow сохраняет дополнительные файлы в каталоге
    {
        std::ofstream marker(venv_path / "keep_me.txt");
        marker << "kept\n";
    }
    VenvCreateOptions allow_opts = reloc_opts;
    allow_opts.on_existing = OnExisting::allow();
    allow_opts.system_site_packages = true;
    create_venv(allow_opts);
    assert(fs::exists(venv_path / "keep_me.txt"));
    auto cfg2 = PyVenvConfiguration::from_dir(venv_path);
    assert(cfg2.has_value() && cfg2->include_system_site_packages == std::optional<bool>(true));

    // 4. --clear на существующем venv удаляет старые файлы
    VenvCreateOptions clear_opts = reloc_opts;
    clear_opts.on_existing.reset();
    clear_opts.clear = true;
    clear_opts.clear_non_virtualenv = ClearNonVirtualenv::Allow;
    create_venv(clear_opts);
    assert(!fs::exists(venv_path / "keep_me.txt"));

    // 5. --clear на не-venv каталоге с ClearNonVirtualenv::Error бросает ClearNonVirtualenv
    fs::path non_venv = tmp.path() / "not-a-venv";
    fs::create_directories(non_venv);
    { std::ofstream f(non_venv / "data.txt"); f << "x\n"; }
    VenvCreateOptions clear_err = reloc_opts;
    clear_err.on_existing.reset();
    clear_err.location = non_venv;
    clear_err.clear = true;
    clear_err.clear_non_virtualenv = ClearNonVirtualenv::Error;
    bool threw_non_venv = false;
    try {
        create_venv(clear_err);
    } catch (const VirtualenvError& e) {
        threw_non_venv = (e.kind == ErrorKind::ClearNonVirtualenv);
        assert(!e.hints.empty());
    }
    assert(threw_non_venv);
    assert(fs::exists(non_venv / "data.txt"));

    // 6. --clear на не-venv каталоге с ClearNonVirtualenv::Allow удаляет каталог
    clear_err.clear_non_virtualenv = ClearNonVirtualenv::Allow;
    create_venv(clear_err);
    assert(!fs::exists(non_venv / "data.txt"));
    assert(fs::exists(non_venv));

    // 7. Совместимость: create(path, python3, seed, pip)
    fs::path compat_path = tmp.path() / "compat-venv";
    bool ok = create(compat_path, "python3", false, false);
    assert(ok);
    assert(fs::exists(compat_path));
    assert(generate_pyvenv_cfg(discover_python("python3"), VenvOptions{compat_path}).find("uv = 0.14.0") != std::string::npos);

    std::cout << "  PASS: relocatable, clear, allow-existing, fail-existing, compat API" << std::endl;
}

} // namespace

int main() {
    std::cout << "=== Virtualenv Test Suite ===" << std::endl;
    test_exists_false();
    test_prompt_and_on_existing();
    test_pyvenv_cfg_parse_write();
    test_template_and_helpers();
    test_relocatable_and_activate_rendering();
    test_create_full_venv();
    test_relocatable_clear_and_on_existing();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
