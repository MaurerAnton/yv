// Тесты крейта yv-install-wheel:
// RECORD (PEP 376), entry_points.txt, генерация скриптов, распаковка,
// установка (Copy / Hardlink), .data/, REQUESTED/INSTALLER/direct_url.json,
// безопасное удаление и защита от path traversal.

#include "yv/install_wheel.hpp"
#include "yv/test_util.hpp"
#include "yv/wheel_builder.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace yv::install;
using yv::test_util::WheelBuilder;

static int g_failures = 0;

#define CHECK(expr)                                                                  \
    do {                                                                             \
        if (!(expr)) {                                                               \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "]: " #expr "\n"; \
            ++g_failures;                                                            \
        }                                                                            \
    } while (0)

static std::string read_all(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

static fs::path make_temp_dir(const std::string& name) {
    fs::path dir = fs::temp_directory_path() / ("yv_test_iw_" + name);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

static Layout make_layout(const fs::path& root, const fs::path& python_exe = "python3") {
    Layout layout;
    layout.sys_executable = python_exe;
    layout.python_version = {3, 12};
#if defined(_WIN32)
    layout.os_name = "nt";
#else
    layout.os_name = "posix";
#endif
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

// 1. Проверка RECORD парсера/сериализатора и нормализации путей
static void test_record_roundtrip() {
    std::string csv =
        "/pkg/__init__.py,sha256=abc123,42\n"
        "pkg-1.0.dist-info/METADATA,\"sha256=def456\",123\n"
        "pkg-1.0.dist-info/RECORD,,\n";
    auto entries = read_record(csv);
    CHECK(entries.size() == 3);
    CHECK(entries[0].path == "pkg/__init__.py");
    CHECK(entries[0].hash == "sha256=abc123");
    CHECK(entries[0].size == 42);
    CHECK(entries[1].hash == "sha256=def456");
    CHECK(!entries[2].hash.has_value());
    CHECK(!entries[2].size.has_value());

    std::string out = write_record_entries_to_string(entries);
    auto reparsed = read_record(out);
    auto sorted_entries = entries;
    std::sort(sorted_entries.begin(), sorted_entries.end());
    CHECK(reparsed == sorted_entries);

    // Проверка SHA-256 base64url без padding
    std::string empty_sha = sha256_base64url("");
    CHECK(empty_sha == "47DEQpj8HBSa-_TImW-5JCeuQeRkm5NMpJWZG3hSuFU");
    auto decoded = base64url_decode(empty_sha);
    CHECK(decoded.has_value() && decoded->size() == 32);
}

// 2. Проверка entry_points.txt: console_scripts, gui_scripts, pip3 rewrite, ошибки
static void test_entry_points() {
    std::string ini =
        "[console_scripts]\n"
        "tool = pkg.cli:main [extra1, extra2]\n"
        "pip3 = pip._internal.cli.main:main\n"
        "pip3.11 = pip._internal.cli.main:main\n"
        "pip3.x = pip._internal.cli.main:main\n"
        "[gui_scripts]\n"
        "MyGui = pkg.gui:run\n";
    auto res = EntryPoints::parse(ini, 12);
    CHECK(std::holds_alternative<EntryPoints>(res));
    const auto& ep = std::get<EntryPoints>(res);
    CHECK(ep.console_scripts.size() == 4); // tool, pip3, pip3.x, pip3.12 (pip3.11 удалён)
    CHECK(ep.gui_scripts.size() == 1);
    CHECK(ep.gui_scripts[0].name == "MyGui");

    bool has_pip3_12 = false;
    bool has_pip3_11 = false;
    for (const auto& s : ep.console_scripts) {
        if (s.name == "pip3.12") has_pip3_12 = true;
        if (s.name == "pip3.11") has_pip3_11 = true;
    }
    CHECK(has_pip3_12 && !has_pip3_11);

    // Некорректное имя скрипта отклоняется
    auto bad1 = EntryPoints::parse("[console_scripts]\nbad+name = pkg:main\n", 12);
    CHECK(std::holds_alternative<std::string>(bad1));
    // Двоеточие вместо `=` отклоняется
    auto bad2 = EntryPoints::parse("[console_scripts]\nscript: pkg:main\n", 12);
    CHECK(std::holds_alternative<std::string>(bad2));
    // Некорректное значение
    auto bad3 = EntryPoints::parse("[console_scripts]\nok = pkg:main [unclosed\n", 12);
    CHECK(std::holds_alternative<std::string>(bad3));
}

// 3. Проверка shebang (короткий и длинный / с пробелом / relocatable)
static void test_shebang_formatting() {
    CHECK(format_shebang("/usr/bin/python3", "posix", false) == "#!/usr/bin/python3\n");

    std::string long_exe = "/" + std::string(135, 'a') + "/bin/python3";
    std::string sb = format_shebang(long_exe, "posix", false);
    CHECK(sb.starts_with("#!/bin/sh\n'''exec' "));
    CHECK(sb.find("\"$0\" \"$@\"") != std::string::npos);

    std::string space_exe = "/opt/my env/bin/python3";
    std::string sb2 = format_shebang(space_exe, "posix", false);
    CHECK(sb2.starts_with("#!/bin/sh\n'''exec' "));

    std::string sb3 = format_shebang("/usr/bin/python3", "posix", true);
    CHECK(sb3.starts_with("#!/bin/sh\n'''exec' "));

    std::string sb_win = format_shebang("C:\\Python312\\python.exe", "nt", false);
    CHECK(sb_win == "#!C:\\Python312\\python.exe\r\n");
}

// 4. Полная установка wheel в режиме Copy + проверка RECORD, скриптов, .data и uninstall
static void test_full_install_and_uninstall() {
    fs::path root = make_temp_dir("full");
    fs::path wheels_dir = root / "wheels";
    fs::create_directories(wheels_dir);

    WheelBuilder wb("demo-pkg", "1.2.3");
    wb.add_package("demo_pkg", "def run():\n    return 0\n")
      .add_console_script("demo-cli", "demo_pkg", "run")
      .add_gui_script("demo-gui", "demo_pkg", "run")
      .add_data_script("helper.sh", "#!python\nprint('hi')\n")
      .add_headers_file("demo_pkg.h", "/* header */\n")
      .add_data_file("share/demo/info.txt", "data payload\n")
      .add_purelib_file("demo_pkg/_extra.py", "X = 1\n");

    fs::path whl_path = wb.write_to(wheels_dir / wb.wheel_filename());
    CHECK(fs::exists(whl_path));

    // 4.1 Предварительное чтение dist-info без распаковки на диск
    auto info = read_dist_info_from_wheel(whl_path);
    CHECK(std::holds_alternative<WheelDistInfoInfo>(info));
    if (std::holds_alternative<WheelDistInfoInfo>(info)) {
        const auto& di = std::get<WheelDistInfoInfo>(info);
        CHECK(di.dist_info_dir == wb.dist_info_dir());
        CHECK(di.metadata.has_value() && di.metadata->find("demo-pkg") != std::string::npos);
        CHECK(di.wheel.has_value() && di.wheel->find("Wheel-Version: 1.0") != std::string::npos);
        CHECK(di.entry_points.has_value());
    }

    // 4.2 Установка из zip в режиме Copy с метаданными Direct + direct_url
    Layout layout = make_layout(root / "env", "/usr/bin/python3");
    InstallOptions opts;
    opts.from_zip = true;
    opts.link_mode = LinkMode::Copy;
    opts.installer_metadata = InstallerMetadata::Direct;
    opts.direct_url = yv::pypi::DirectUrl::archive_url(
        yv::DisplaySafeUrl::parse("https://example.com/demo_pkg-1.2.3-py3-none-any.whl"));
    install_wheel(layout, whl_path, opts);

    // Проверяем установленные файлы пакета и .data
    fs::path sp = layout.scheme.purelib;
    CHECK(fs::exists(sp / "demo_pkg" / "__init__.py"));
    CHECK(fs::exists(sp / "demo_pkg" / "_extra.py"));
    CHECK(fs::exists(layout.scheme.scripts / "demo-cli"));
    CHECK(fs::exists(layout.scheme.scripts / "demo-gui"));
    CHECK(fs::exists(layout.scheme.scripts / "helper.sh"));
    CHECK(fs::exists(layout.scheme.headers / "demo_pkg.h"));
    CHECK(fs::exists(layout.scheme.data / "share" / "demo" / "info.txt"));
    // .data каталог должен быть удалён
    CHECK(!fs::exists(sp / "demo_pkg-1.2.3.data"));

    // Проверяем shebang, содержимое и права 0755 сгенерированного console-скрипта
    fs::path cli_path = layout.scheme.scripts / "demo-cli";
    std::string cli_content = read_all(cli_path);
    CHECK(cli_content.starts_with("#!/usr/bin/python3\n"));
    CHECK(cli_content.find("from demo_pkg import run") != std::string::npos);
    CHECK(cli_content.find("sys.exit(run())") != std::string::npos);
    if (layout.os_name == "posix") {
        auto perms = fs::status(cli_path).permissions();
        CHECK((perms & fs::perms::owner_exec) != fs::perms::none);
        CHECK(yv::fs_util::is_executable(cli_path));
    }

    // Проверяем shebang в .data/scripts/helper.sh
    std::string helper_content = read_all(layout.scheme.scripts / "helper.sh");
    CHECK(helper_content.starts_with("#!/usr/bin/python3\n"));

    // Проверяем метаданные установщика
    fs::path dist_info = sp / wb.dist_info_dir();
    CHECK(read_all(dist_info / "INSTALLER") == "yv\n");
    CHECK(fs::exists(dist_info / "REQUESTED"));
    CHECK(fs::exists(dist_info / "direct_url.json"));

    // Проверяем RECORD: все файлы присутствуют, валидация SHA-256 проходит
    auto rec_entries = read_record_file(dist_info / "RECORD", true);
    CHECK(rec_entries.size() >= 10);
    std::vector<std::string> errors;
    CHECK(verify_record(sp, rec_entries, &errors));
    // Проверяем, что запись для demo_pkg/__init__.py имеет корректный hash и size
    bool found_init = false;
    for (const auto& e : rec_entries) {
        if (e.path == "demo_pkg/__init__.py") {
            found_init = true;
            CHECK(e.hash.has_value() && e.hash->starts_with("sha256="));
            CHECK(e.size.has_value() && *e.size == read_all(sp / "demo_pkg" / "__init__.py").size());
            CHECK(verify_record_entry_hash(sp / "demo_pkg" / "__init__.py", e));
        }
    }
    CHECK(found_init);

    // 4.3 Чистое удаление через uninstall_wheel
    UninstallStats stats = uninstall_wheel(dist_info);
    CHECK(stats.file_count >= 8);
    CHECK(!fs::exists(dist_info));
    CHECK(!fs::exists(sp / "demo_pkg"));
    CHECK(!fs::exists(cli_path));
    CHECK(!fs::exists(layout.scheme.scripts / "demo-gui"));
    CHECK(!fs::exists(layout.scheme.headers / "demo_pkg.h"));
    CHECK(!fs::exists(layout.scheme.data / "share" / "demo" / "info.txt"));

    fs::remove_all(root);
}

// 5. Установка в режиме Hardlink и Transitive (REQUESTED должен отсутствовать)
static void test_hardlink_install() {
    fs::path root = make_temp_dir("hardlink");
    WheelBuilder wb("hl-pkg", "0.5.0");
    wb.add_module("hl_mod.py", "VALUE = 42\n");
    fs::path whl_path = wb.write_to(root / wb.wheel_filename());

    Layout layout = make_layout(root / "env", "/usr/bin/python3");
    InstallOptions opts;
    opts.from_zip = true;
    opts.link_mode = LinkMode::Hardlink;
    opts.installer_metadata = InstallerMetadata::Transitive;
    install_wheel(layout, whl_path, opts);

    fs::path mod_path = layout.scheme.purelib / "hl_mod.py";
    fs::path dist_info = layout.scheme.purelib / wb.dist_info_dir();
    CHECK(fs::exists(mod_path));
    CHECK(fs::exists(dist_info / "INSTALLER"));
    CHECK(!fs::exists(dist_info / "REQUESTED"));

    // Валидация RECORD и удаление
    auto entries = read_record_file(dist_info / "RECORD", true);
    CHECK(verify_record(layout.scheme.purelib, entries));
    UninstallStats stats = uninstall_wheel(dist_info);
    CHECK(stats.file_count >= 3);
    CHECK(!fs::exists(mod_path));
    CHECK(!fs::exists(dist_info));

    fs::remove_all(root);
}

// 6. Защита от path traversal при удалении и валидация WHEEL
static void test_security_and_validation() {
    CHECK(is_safe_record_path("pkg/file.py"));
    CHECK(!is_safe_record_path("../outside.txt"));
    CHECK(!is_safe_record_path("pkg/../../outside.txt"));
    CHECK(!is_safe_record_path("/etc/passwd"));

    // Подделываем .dist-info с RECORD, содержащим `../escaped.txt`
    fs::path root = make_temp_dir("security");
    fs::path sp = root / "site-packages";
    fs::path outside_dir = root / "site-packages_evil";
    fs::create_directories(sp);
    fs::create_directories(outside_dir);

    fs::path dist_info = sp / "evil-1.0.dist-info";
    fs::create_directories(dist_info);
    fs::path outside_file = outside_dir / "secret.txt";
    {
        std::ofstream out(outside_file);
        out << "keep";
    }
    // Ссылка вида `../site-packages_evil/secret.txt` выходит за пределы `sp`
    {
        std::ofstream out(dist_info / "RECORD");
        out << "../site-packages_evil/secret.txt,,\n";
    }
    bool threw = false;
    try {
        (void)uninstall_wheel(dist_info);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    // Внешний файл должен уцелеть!
    CHECK(fs::exists(outside_file));

    // Проверка WHEEL с неподдерживаемой мажорной версией 2.0
    auto bad_wheel = WheelMetadata::parse("Wheel-Version: 2.0\nRoot-Is-Purelib: true\n");
    CHECK(std::holds_alternative<std::string>(bad_wheel));
    // Отсутствие Wheel-Version
    auto missing_ver = WheelMetadata::parse("Root-Is-Purelib: true\n");
    CHECK(std::holds_alternative<std::string>(missing_ver));
    // Корректный WHEEL 1.1 с Root-Is-Purelib: false
    auto plat_wheel = WheelMetadata::parse("Wheel-Version: 1.1\nRoot-Is-Purelib: false\n");
    CHECK(std::holds_alternative<WheelMetadata>(plat_wheel));
    if (std::holds_alternative<WheelMetadata>(plat_wheel)) {
        CHECK(std::get<WheelMetadata>(plat_wheel).lib_kind() == LibKind::Plat);
    }

    fs::remove_all(root);
}

// 7. Проверка обратной совместимости (WheelName, WheelInstaller, Linker)
static void test_legacy_compat() {
    auto wn = WheelName::parse("pip-25.0.1-1-py3-none-any.whl");
    CHECK(wn.has_value());
    if (wn.has_value()) {
        CHECK(wn->distribution == "pip");
        CHECK(wn->version == "25.0.1");
        CHECK(wn->build_tag == "1");
        CHECK(wn->to_string() == "pip-25.0.1-1-py3-none-any.whl");
    }

    fs::path root = make_temp_dir("legacy");
    WheelBuilder wb("compat-pkg", "1.0.0");
    wb.add_module("compat_mod.py", "OK = True\n")
      .add_console_script("compat-cli", "compat_mod", "main");
    fs::path whl_path = wb.write_to(root / wb.wheel_filename());
    fs::path target = root / "sp";
    fs::create_directories(target);

    WheelInstaller installer;
    CHECK(installer.install(whl_path.string(), target.string(), true, false));
    CHECK(fs::exists(target / "compat_mod.py"));
    CHECK(fs::exists(target / "compat-cli"));
    auto files = installer.get_installed_files("compat-pkg", target.string());
    CHECK(files.size() >= 4);
    CHECK(installer.uninstall("compat-pkg", target.string()));
    CHECK(!fs::exists(target / "compat_mod.py"));

    // Проверка Linker
    Linker linker;
    linker.set_mode(Linker::Mode::Copy);
    fs::path src_f = root / "a.txt";
    fs::path dst_f = root / "b.txt";
    { std::ofstream out(src_f); out << "hello"; }
    CHECK(linker.link(src_f, dst_f));
    CHECK(read_all(dst_f) == "hello");

    fs::remove_all(root);
}

int main() {
    test_record_roundtrip();
    test_entry_points();
    test_shebang_formatting();
    test_full_install_and_uninstall();
    test_hardlink_install();
    test_security_and_validation();
    test_legacy_compat();

    if (g_failures > 0) {
        std::cerr << "test_install_wheel: " << g_failures << " failure(s)\n";
        return 1;
    }
    std::cout << "test_install_wheel: ALL PASSED\n";
    return 0;
}
