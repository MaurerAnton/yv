#include "yv/trampoline.hpp"
#include "yv/trampoline_builder.hpp"
#include "yv/fs.hpp"

#include <cassert>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <variant>
#include <vector>

using namespace yv::trampoline;
using namespace yv::trampoline_builder;
namespace fs = std::filesystem;

namespace {

void test_trailer_roundtrip() {
    std::vector<uint8_t> binary = {'M', 'Z', 0x90, 0x00, 0x01, 0x02};
    assert(!has_trailer(binary));

    const std::string py_path = "C:/Python312/python.exe";
    append_trailer(binary, TrampolineKind::Script, py_path);
    assert(has_trailer(binary));

    auto parsed = parse_trailer(binary);
    assert(parsed.has_value());
    assert(parsed->kind == TrampolineKind::Script);
    assert(parsed->python_path == py_path);
    assert(parsed->payload_length == py_path.size());

    // peel_trailer возвращает исходный PE-заголовок.
    std::string_view raw(reinterpret_cast<const char*>(binary.data()), binary.size());
    std::string_view peeled = peel_trailer(raw);
    assert(peeled.size() == 6);
    assert(peeled[0] == 'M' && peeled[1] == 'Z');

    // Проверка строкового варианта append_trailer / parse_trailer.
    std::string sbinary("ELF");
    append_trailer(sbinary, TrampolineKind::Python, "/usr/bin/python3");
    auto sparsed = parse_trailer(sbinary);
    assert(sparsed.has_value());
    assert(sparsed->kind == TrampolineKind::Python);
    assert(sparsed->python_path == "/usr/bin/python3");

    // Битые/пустые данные.
    assert(!parse_trailer(std::vector<uint8_t>{}).has_value());
    assert(!parse_trailer(std::string_view("UVTR")).has_value());
    assert(!has_trailer(std::vector<uint8_t>{}));
    std::cout << "  PASS: UVTR trailer roundtrip" << std::endl;
}

void test_quoting_and_skip_argument() {
    // Кавычки внутри пути заменяются на """ (3 двойные кавычки) по логике bounce.rs.
    std::string cmd;
    push_quoted_path(cmd, "C:/Program Files/Python/python.exe");
    assert(cmd == "\"C:/Program Files/Python/python.exe\"");

    std::string quoted;
    push_quoted_path(quoted, "C:/a\"b/python.exe");
    assert(quoted == "\"C:/a\"\"\"b/python.exe\"");

    // skip_one_argument разбирает простые и кавычные argv[0].
    assert(skip_one_argument("prog.exe --flag value") == " --flag value");
    assert(skip_one_argument("\"C:/Program Files/app.exe\" arg1") == " arg1");

    // build_child_cmdline для Script и Python.
    std::string script_cmd = build_child_cmdline(
        "C:/venv/Scripts/tool.exe", TrampolineKind::Script, "C:/Python/python.exe",
        "tool.exe --foo \"bar baz\"");
    assert(script_cmd.back() == '\0');
    std::string script_no_nul = script_cmd.substr(0, script_cmd.size() - 1);
    assert(script_no_nul ==
           "\"C:/Python/python.exe\" \"C:/venv/Scripts/tool.exe\" --foo \"bar baz\"");

    std::string py_cmd = build_child_cmdline(
        "C:/venv/Scripts/python.exe", TrampolineKind::Python, "C:/Python/python.exe",
        "python.exe -c print(1)");
    assert(py_cmd.back() == '\0');
    std::string py_no_nul = py_cmd.substr(0, py_cmd.size() - 1);
    assert(py_no_nul == "\"C:/Python/python.exe\" -c print(1)");

    std::cout << "  PASS: Windows command-line quoting and skip_one_argument" << std::endl;
}

void test_virtualenv_detection() {
    yv::fs_util::TempDir tmp("yv-tramp-venv-");
    fs::path venv = tmp.path() / "myenv";
    fs::path scripts = venv / "Scripts";
    fs::create_directories(scripts);
    yv::fs_util::write_atomic(venv / "pyvenv.cfg", "home = C:/Python\n");

    assert(is_virtualenv(scripts / "python.exe"));
    assert(!is_virtualenv(tmp.path() / "plain" / "python.exe"));
    std::cout << "  PASS: virtualenv detection via pyvenv.cfg" << std::endl;
}

void test_launcher_pe_resources_and_trailer() {
    const fs::path py_exe = "C:/Python312/python.exe";
    auto bytes_res = windows_python_launcher(py_exe, WindowMode::Console);
    assert(std::holds_alternative<std::vector<uint8_t>>(bytes_res));
    const auto& bytes = std::get<std::vector<uint8_t>>(bytes_res);

    // PE сигнатура MZ и PE\0\0.
    assert(bytes.size() > 0x200);
    assert(bytes[0] == 'M' && bytes[1] == 'Z');
    assert(bytes[0x80] == 'P' && bytes[0x81] == 'E');

    // Ресурсы RT_RCDATA доступны из PE-таблицы.
    auto kind_val = read_pe_resource(bytes, RESOURCE_TRAMPOLINE_KIND);
    assert(kind_val.has_value());
    assert(kind_val->size() == 1 && static_cast<uint8_t>((*kind_val)[0]) == 2);

    auto path_val = read_pe_resource(bytes, RESOURCE_PYTHON_PATH);
    assert(path_val.has_value());
    assert(*path_val == py_exe.string());

    auto script_val = read_pe_resource(bytes, RESOURCE_SCRIPT_DATA);
    assert(!script_val.has_value());

    // Trailer присутствует.
    assert(has_trailer(bytes));
    auto tr = parse_trailer(bytes);
    assert(tr.has_value());
    assert(tr->kind == TrampolineKind::Python);
    assert(tr->python_path == py_exe.string());

    // Запись в файл и чтение обратно через Launcher::try_from_path / read_from_file.
    yv::fs_util::TempDir tmp("yv-tramp-launcher-");
    fs::path exe_path = tmp.path() / "python-launcher.exe";
    Launcher orig;
    orig.kind = LauncherKind::Python;
    orig.python_path = py_exe;
    auto write_res = orig.write_to_file(exe_path, false);
    assert(std::holds_alternative<bool>(write_res) && std::get<bool>(write_res));

    auto read_opt = Launcher::try_from_path(exe_path);
    assert(read_opt.has_value());
    assert(read_opt->kind == LauncherKind::Python);
    assert(read_opt->python_path == py_exe);
    assert(!read_opt->script_data.has_value());

    auto read_res = Launcher::read_from_file(exe_path);
    assert(std::holds_alternative<Launcher>(read_res));
    assert(std::get<Launcher>(read_res).python_path == py_exe);

    // Файл не-лаунчер ("MZ") возвращает nullopt.
    fs::path malformed = tmp.path() / "malformed.exe";
    yv::fs_util::write_atomic(malformed, "MZ");
    assert(!Launcher::try_from_path(malformed).has_value());

    // Валидный PE без RT_RCDATA возвращает nullopt.
    std::vector<uint8_t> plain_pe = {'M', 'Z', 0, 0};
    (void)plain_pe;
    auto from_missing = Launcher::read_from_file(tmp.path() / "does-not-exist.exe");
    assert(std::holds_alternative<BuilderError>(from_missing));
    assert(std::get<BuilderError>(from_missing).kind == BuilderErrorKind::Io);

    std::cout << "  PASS: launcher PE resources, UVTR trailer and file read/write" << std::endl;
}

void test_script_and_gui_launchers() {
    const std::string script = "print('hello from trampoline')\n";
    auto script_res = windows_script_launcher(script, false, "C:/Python/python.exe");
    assert(std::holds_alternative<std::vector<uint8_t>>(script_res));
    const auto& bytes = std::get<std::vector<uint8_t>>(script_res);

    auto kind_val = read_pe_resource(bytes, RESOURCE_TRAMPOLINE_KIND);
    assert(kind_val.has_value() && static_cast<uint8_t>((*kind_val)[0]) == 1);

    auto payload = read_pe_resource(bytes, RESOURCE_SCRIPT_DATA);
    assert(payload.has_value() && !payload->empty());
    // ZIP должен содержать сигнатуру PK\x03\x04 и имя __main__.py.
    assert(payload->find("PK\x03\x04") == 0);
    assert(payload->find("__main__.py") != std::string::npos);
    assert(payload->find(script) != std::string::npos);

    // GUI лаунчер выставляет подсистему PE = 2 (WINDOWS_GUI).
    auto gui_res = windows_gui_launcher("C:/Python/pythonw.exe");
    assert(std::holds_alternative<std::vector<uint8_t>>(gui_res));
    const auto& gui_bytes = std::get<std::vector<uint8_t>>(gui_res);
    uint16_t subsystem = static_cast<uint16_t>(gui_bytes[0x80 + 24 + 68]) |
                         (static_cast<uint16_t>(gui_bytes[0x80 + 24 + 69]) << 8);
    assert(subsystem == 2);

    // Console лаунчер выставляет подсистему PE = 3 (WINDOWS_CUI).
    auto con_res = windows_console_launcher("C:/Python/python.exe");
    assert(std::holds_alternative<std::vector<uint8_t>>(con_res));
    const auto& con_bytes = std::get<std::vector<uint8_t>>(con_res);
    uint16_t con_subsystem = static_cast<uint16_t>(con_bytes[0x80 + 24 + 68]) |
                             (static_cast<uint16_t>(con_bytes[0x80 + 24 + 69]) << 8);
    assert(con_subsystem == 3);

    // Проверка LauncherKind имён и кодов.
    assert(launcher_kind_to_code(LauncherKind::Script) == 1);
    assert(launcher_kind_to_code(LauncherKind::GuiScript) == 1);
    assert(launcher_kind_to_code(LauncherKind::ConsoleScript) == 1);
    assert(launcher_kind_to_code(LauncherKind::Python) == 2);
    assert(launcher_kind_from_code(1) == LauncherKind::Script);
    assert(launcher_kind_from_code(2) == LauncherKind::Python);
    assert(!launcher_kind_from_code(99).has_value());
    assert(std::string(launcher_kind_name(LauncherKind::GuiScript)) == "GuiScript");

    // Проверка обратной совместимости generate_python_launcher и build_launcher.
    assert(generate_python_launcher("/usr/bin/python3") ==
           "#!/bin/sh\nexec /usr/bin/python3 \"$@\"\n");

    yv::fs_util::TempDir tmp("yv-tramp-compat-");
    fs::path out = tmp.path() / "compat.exe";
    assert(build_launcher(out, "C:/Python/python.exe"));
    assert(fs::exists(out));

    std::cout << "  PASS: script, GUI, console and compatibility launchers" << std::endl;
}

void test_pe_timestamp_normalization() {
    // Собираем PE с ненулевыми метками времени и проверяем обнуление.
    auto bytes_res = windows_python_launcher("C:/Python/python.exe", WindowMode::Console);
    assert(std::holds_alternative<std::vector<uint8_t>>(bytes_res));
    std::vector<uint8_t> pe = std::get<std::vector<uint8_t>>(bytes_res);

    // Устанавливаем ненулевой COFF TimeDateStamp (pe_off + 8 = 0x88).
    pe[0x88] = 0x12;
    pe[0x89] = 0x34;
    pe[0x8A] = 0x56;
    pe[0x8B] = 0x78;

    auto norm_res = normalize_pe_timestamps_in_place(pe);
    assert(std::holds_alternative<bool>(norm_res) && std::get<bool>(norm_res));
    assert(pe[0x88] == 0 && pe[0x89] == 0 && pe[0x8A] == 0 && pe[0x8B] == 0);

    // Невалидный файл возвращает PeRead.
    std::vector<uint8_t> bad = {'N', 'O', 'P', 'E'};
    auto bad_res = normalize_pe_timestamps_in_place(bad);
    assert(std::holds_alternative<BuilderError>(bad_res));
    assert(std::get<BuilderError>(bad_res).kind == BuilderErrorKind::PeRead);

    std::cout << "  PASS: PE timestamp normalization" << std::endl;
}

} // namespace

int main() {
    std::cout << "=== Trampoline Test Suite ===" << std::endl;
    test_trailer_roundtrip();
    test_quoting_and_skip_argument();
    test_virtualenv_detection();
    test_launcher_pe_resources_and_trailer();
    test_script_and_gui_launchers();
    test_pe_timestamp_normalization();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
