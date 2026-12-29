#include "yv/command_support.hpp"

#include <cassert>
#include <chrono>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace yv::command_support;

namespace {

void test_exit_status() {
    auto s0 = ExitStatus::success();
    assert(s0.exit_code() == 0);
    assert(s0.code() == 0);
    assert(s0.is_success());
    assert(!s0.is_failure() && !s0.is_error() && !s0.is_external());
    assert(ExitStatus::Success.exit_code() == 0);

    auto s1 = ExitStatus::failure();
    assert(s1.exit_code() == 1);
    assert(s1.is_failure());
    assert(ExitStatus::Failure.exit_code() == 1);

    auto s2 = ExitStatus::error();
    assert(s2.exit_code() == 2);
    assert(s2.is_error());
    assert(ExitStatus::Error.exit_code() == 2);

    auto ext = ExitStatus::external(127);
    assert(ext.is_external());
    assert(ext.exit_code() == 127);
    assert(ext.code() == 127);
    assert(ExitStatus::External(42).exit_code() == 42);
    assert(ExitStatus::External(42).to_string() == "external(42)");
    assert(DiagnosticsReporter::exit_code(s1) == 1);
    assert(DiagnosticsReporter::exit_code(s2) == 2);
    assert(DiagnosticsReporter::status_for_error(true).is_failure());
    assert(DiagnosticsReporter::status_for_error(false).is_error());

    std::cout << "  PASS: ExitStatus" << std::endl;
}

void test_format_duration() {
    assert(format_duration(std::chrono::milliseconds(0)) == "0ms");
    assert(format_duration(std::chrono::milliseconds(12)) == "12ms");
    assert(format_duration(std::chrono::milliseconds(999)) == "999ms");
    assert(format_duration(std::chrono::milliseconds(1000)) == "1.00s");
    assert(format_duration(std::chrono::milliseconds(1250)) == "1.25s");
    assert(format_duration(std::chrono::milliseconds(60000)) == "1m 0s");
    assert(format_duration(std::chrono::milliseconds(125000)) == "2m 5s");
    assert(format_duration(std::chrono::milliseconds(3720000)) == "1h 2m");
    std::cout << "  PASS: format_duration" << std::endl;
}

void test_format_bytes_and_pluralize() {
    auto b0 = format_bytes(0);
    assert(!b0.empty());
    auto b1024 = format_bytes(1024);
    assert(!b1024.empty());
    auto b_mb = format_bytes(2ULL * 1024 * 1024);
    assert(!b_mb.empty());

    assert(pluralize(0, "package", "packages") == "0 packages");
    assert(pluralize(1, "package", "packages") == "1 package");
    assert(pluralize(2, "package", "packages") == "2 packages");
    assert(pluralize(1, "byte", "bytes") == "1 byte");
    assert(pluralize(5, "byte", "bytes") == "5 bytes");
    std::cout << "  PASS: format_bytes and pluralize" << std::endl;
}

void test_printer_modes_and_statuses() {
    auto p_default = Printer::from_settings(0, 0, false);
    assert(p_default.mode() == PrinterMode::Default);
    assert(!p_default.suppresses_progress());
    assert(p_default.stdout_enabled());
    assert(p_default.stdout_important_enabled());
    assert(p_default.stderr_enabled());

    auto p_quiet = Printer::from_settings(1, 0, false);
    assert(p_quiet.mode() == PrinterMode::Quiet);
    assert(p_quiet.suppresses_progress());
    assert(!p_quiet.stdout_enabled());
    assert(p_quiet.stdout_important_enabled());

    auto p_silent = Printer::from_settings(2, 0, false);
    assert(p_silent.mode() == PrinterMode::Silent);
    assert(!p_silent.stdout_enabled());
    assert(!p_silent.stdout_important_enabled());
    assert(!p_silent.stderr_enabled());
    assert(!p_silent.stderr_important_enabled());

    auto p_verbose = Printer::from_settings(0, 2, false);
    assert(p_verbose.mode() == PrinterMode::Verbose);
    assert(p_verbose.suppresses_progress());
    assert(p_verbose.stdout_enabled());
    assert(p_verbose.stderr_enabled());

    auto p_noprogress = Printer::from_settings(0, 0, true);
    assert(p_noprogress.mode() == PrinterMode::NoProgress);
    assert(p_noprogress.suppresses_progress());

    // Форматирование сообщений паритета с uv
    assert(p_default.format_resolved(3, std::chrono::milliseconds(12)) ==
           "Resolved 3 packages in 12ms");
    assert(p_default.format_resolved(1, std::chrono::milliseconds(1200)) ==
           "Resolved 1 package in 1.20s");
    assert(p_default.format_prepared(1) == "Prepared 1 package");
    assert(p_default.format_prepared(5) == "Prepared 5 packages");
    assert(p_default.format_installed(2) == "Installed 2 packages");
    assert(p_default.format_uninstalled(1) == "Uninstalled 1 package");
    assert(p_default.format_audited(4) == "Audited 4 packages");
    assert(p_default.format_checked(0) == "Checked 0 packages");
    assert(p_default.format_added(2) == "Added 2 packages");
    assert(p_default.format_removed(3) == "Removed 3 packages");

    assert(p_default.format_package_added("numpy", "1.26.0") == "+ numpy==1.26.0");
    assert(p_default.format_package_removed("numpy", "0.9") == "- numpy==0.9");
    assert(p_default.format_package_reinstalled("numpy", "1.1") == "~ numpy==1.1");
    assert(p_default.format_package_upgraded("numpy", "1.0", "1.1") ==
           "~ numpy==1.1 (from numpy==1.0)");

    // Проверка потоков с Default и Quiet
    std::ostringstream out1;
    p_default.print_resolved(2, std::chrono::milliseconds(5), out1);
    p_default.print_package_added("foo", "1.0", out1);
    p_default.print_package_removed("bar", "0.9", out1);
    p_default.print_package_reinstalled("baz", "1.1", out1);
    assert(out1.str().find("Resolved 2 packages in 5ms\n") != std::string::npos);
    assert(out1.str().find("+ foo==1.0\n") != std::string::npos);
    assert(out1.str().find("- bar==0.9\n") != std::string::npos);
    assert(out1.str().find("~ baz==1.1\n") != std::string::npos);

    // Quiet подавляет обычный stdout, но сохраняет важный
    std::ostringstream qout;
    p_quiet.write_stdout("debug line", qout);
    p_quiet.write_stdout_important("important line", qout);
    assert(qout.str() == "important line\n");

    // Silent подавляет всё
    std::ostringstream sout;
    p_silent.write_stdout_important("hidden", sout);
    p_silent.write_json("{\"a\":1}", sout);
    assert(sout.str().empty());

    // JSON выводится в Default даже при NoProgress
    std::ostringstream jout;
    p_noprogress.write_json("{\"ok\":true}", jout);
    assert(jout.str() == "{\"ok\":true}\n");
    std::cout << "  PASS: Printer modes, statuses, and streams" << std::endl;
}

void test_diagnostics_reporter() {
    DiagnosticsReporter rep(yv::ColorChoice::Never, false);

    // Ошибка с подсказками без цвета
    yv::Hints hints = yv::Hints::none();
    hints.push(yv::Hint("Try running with --verbose", yv::HintOrdering::Any));
    hints.push(yv::Hint("Check your network connection", yv::HintOrdering::Last));
    std::ostringstream err_out;
    rep.print_error(std::runtime_error("Failed to resolve package"), hints, err_out);
    std::string printed = err_out.str();
    assert(printed.find("error: Failed to resolve package") != std::string::npos);
    assert(printed.find("Try running with --verbose") != std::string::npos);
    assert(printed.find("Check your network connection") != std::string::npos);
    // В режиме Never не должно быть ANSI-последовательностей
    assert(printed.find("\x1b[") == std::string::npos);

    // yv::Error с встроенными подсказками
    yv::Error err("No solution found");
    err.add_hint("Try relaxing the version constraints");
    std::ostringstream eout;
    rep.print_error(err, eout);
    assert(eout.str().find("error: No solution found") != std::string::npos);
    assert(eout.str().find("Try relaxing the version constraints") != std::string::npos);

    // Diagnostic
    yv::Diagnostic diag;
    diag.level = "error";
    diag.message = "Package not found";
    diag.causes.push_back("HTTP 404 from index");
    std::ostringstream dout;
    rep.print_diagnostic(diag, dout);
    assert(dout.str().find("Package not found") != std::string::npos);
    assert(dout.str().find("HTTP 404 from index") != std::string::npos);

    // Warning, info, success
    std::ostringstream wout, iout, sout;
    rep.print_warning("Deprecated flag", wout);
    assert(wout.str() == "warning: Deprecated flag\n");
    rep.print_info("Using cache", iout);
    assert(iout.str() == "info: Using cache\n");
    rep.print_success("Done", sout);
    assert(sout.str() == "Done\n");

    // С цветом Always
    DiagnosticsReporter color_rep(yv::ColorChoice::Always, true);
    std::ostringstream cout_warn, cout_err;
    color_rep.print_warning("Colored warning", cout_warn);
    assert(cout_warn.str().find("\x1b[33m") != std::string::npos);
    color_rep.print_error(std::runtime_error("Colored error"), yv::Hints::none(), cout_err);
    assert(cout_err.str().find("\x1b[") != std::string::npos);

    std::cout << "  PASS: DiagnosticsReporter" << std::endl;
}

} // namespace

int main() {
    std::cout << "=== Command Support Test Suite ===" << std::endl;
    test_exit_status();
    test_format_duration();
    test_format_bytes_and_pluralize();
    test_printer_modes_and_statuses();
    test_diagnostics_reporter();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
