#include "yv/command_support.hpp"

#include <cmath>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace yv::command_support {

// ============================================================================
// ExitStatus
// ============================================================================

ExitStatus ExitStatus::External(std::uint8_t code) {
    return ExitStatus{Kind::External, code};
}

std::string ExitStatus::to_string() const {
    switch (kind) {
        case Kind::Success:
            return "success";
        case Kind::Failure:
            return "failure";
        case Kind::Error:
            return "error";
        case Kind::External:
            return "external(" + std::to_string(external_code) + ")";
    }
    return "error";
}

// ============================================================================
// format_duration / format_bytes / pluralize
// ============================================================================

std::string format_duration(std::chrono::milliseconds duration) {
    const auto total_ms = duration.count();
    if (total_ms <= 0) {
        return "0ms";
    }
    if (total_ms < 1000) {
        return std::to_string(total_ms) + "ms";
    }

    const auto total_s = total_ms / 1000;
    if (total_s < 60) {
        const double secs = static_cast<double>(total_ms) / 1000.0;
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2) << secs << "s";
        return oss.str();
    }

    const auto total_m = total_s / 60;
    if (total_m < 60) {
        const auto rem_s = total_s % 60;
        return std::to_string(total_m) + "m " + std::to_string(rem_s) + "s";
    }

    const auto total_h = total_m / 60;
    const auto rem_m = total_m % 60;
    return std::to_string(total_h) + "h " + std::to_string(rem_m) + "m";
}

std::string format_bytes(std::uint64_t bytes) {
    return yv::format_human_readable_bytes(bytes);
}

std::string pluralize(std::size_t count, std::string_view singular, std::string_view plural) {
    std::ostringstream oss;
    oss << count << ' ' << (count == 1 ? singular : plural);
    return oss.str();
}

// ============================================================================
// Printer
// ============================================================================

Printer::Printer(PrinterMode mode) : mode_(mode) {}

Printer Printer::from_settings(int quiet, int verbose, bool no_progress) {
    if (quiet >= 2) {
        return Printer(PrinterMode::Silent);
    }
    if (quiet == 1) {
        return Printer(PrinterMode::Quiet);
    }
    if (verbose > 0) {
        return Printer(PrinterMode::Verbose);
    }
    if (no_progress) {
        return Printer(PrinterMode::NoProgress);
    }
    return Printer(PrinterMode::Default);
}

bool Printer::suppresses_progress() const noexcept {
    return mode_ != PrinterMode::Default;
}

bool Printer::stdout_important_enabled() const noexcept {
    return mode_ != PrinterMode::Silent;
}

bool Printer::stdout_enabled() const noexcept {
    return mode_ != PrinterMode::Silent && mode_ != PrinterMode::Quiet;
}

bool Printer::stderr_important_enabled() const noexcept {
    return mode_ != PrinterMode::Silent;
}

bool Printer::stderr_enabled() const noexcept {
    return mode_ == PrinterMode::Default || mode_ == PrinterMode::Verbose;
}

std::string Printer::format_resolved(std::size_t count,
                                     std::chrono::milliseconds duration) const {
    return "Resolved " + pluralize(count, "package", "packages") + " in " +
           format_duration(duration);
}

std::string Printer::format_prepared(std::size_t count) const {
    return "Prepared " + pluralize(count, "package", "packages");
}

std::string Printer::format_installed(std::size_t count) const {
    return "Installed " + pluralize(count, "package", "packages");
}

std::string Printer::format_uninstalled(std::size_t count) const {
    return "Uninstalled " + pluralize(count, "package", "packages");
}

std::string Printer::format_audited(std::size_t count) const {
    return "Audited " + pluralize(count, "package", "packages");
}

std::string Printer::format_checked(std::size_t count) const {
    return "Checked " + pluralize(count, "package", "packages");
}

std::string Printer::format_added(std::size_t count) const {
    return "Added " + pluralize(count, "package", "packages");
}

std::string Printer::format_removed(std::size_t count) const {
    return "Removed " + pluralize(count, "package", "packages");
}

std::string Printer::format_package_added(std::string_view name, std::string_view version) const {
    std::string out = "+ ";
    out += name;
    if (!version.empty()) {
        out += "==";
        out += version;
    }
    return out;
}

std::string Printer::format_package_removed(std::string_view name, std::string_view version) const {
    std::string out = "- ";
    out += name;
    if (!version.empty()) {
        out += "==";
        out += version;
    }
    return out;
}

std::string Printer::format_package_reinstalled(std::string_view name,
                                                std::string_view version) const {
    std::string out = "~ ";
    out += name;
    if (!version.empty()) {
        out += "==";
        out += version;
    }
    return out;
}

std::string Printer::format_package_upgraded(std::string_view name,
                                             std::string_view from_version,
                                             std::string_view to_version) const {
    std::string out = "~ ";
    out += name;
    out += "==";
    out += to_version;
    if (!from_version.empty()) {
        out += " (from ";
        out += name;
        out += "==";
        out += from_version;
        out += ")";
    }
    return out;
}

void Printer::print_resolved(std::size_t count,
                             std::chrono::milliseconds duration,
                             std::ostream& out) const {
    write_stdout_important(format_resolved(count, duration), out);
}

void Printer::print_prepared(std::size_t count, std::ostream& out) const {
    write_stdout_important(format_prepared(count), out);
}

void Printer::print_installed(std::size_t count, std::ostream& out) const {
    write_stdout_important(format_installed(count), out);
}

void Printer::print_uninstalled(std::size_t count, std::ostream& out) const {
    write_stdout_important(format_uninstalled(count), out);
}

void Printer::print_audited(std::size_t count, std::ostream& out) const {
    write_stdout_important(format_audited(count), out);
}

void Printer::print_package_added(std::string_view name,
                                  std::string_view version,
                                  std::ostream& out) const {
    write_stdout_important(format_package_added(name, version), out);
}

void Printer::print_package_removed(std::string_view name,
                                    std::string_view version,
                                    std::ostream& out) const {
    write_stdout_important(format_package_removed(name, version), out);
}

void Printer::print_package_reinstalled(std::string_view name,
                                        std::string_view version,
                                        std::ostream& out) const {
    write_stdout_important(format_package_reinstalled(name, version), out);
}

void Printer::write_stdout(std::string_view text, std::ostream& out) const {
    if (!stdout_enabled()) return;
    out << text << '\n';
}

void Printer::write_stdout_important(std::string_view text, std::ostream& out) const {
    if (!stdout_important_enabled()) return;
    out << text << '\n';
}

void Printer::write_stderr(std::string_view text, std::ostream& err) const {
    if (!stderr_enabled()) return;
    err << text << '\n';
}

void Printer::write_stderr_important(std::string_view text, std::ostream& err) const {
    if (!stderr_important_enabled()) return;
    err << text << '\n';
}

void Printer::write_json(std::string_view json, std::ostream& out) const {
    if (!stdout_important_enabled()) return;
    out << json << '\n';
}

// ============================================================================
// DiagnosticsReporter
// ============================================================================

DiagnosticsReporter::DiagnosticsReporter(yv::ColorChoice color, bool verbose)
    : color_(color), verbose_(verbose) {}

std::ostream& DiagnosticsReporter::default_out_stream() {
    return std::cout;
}

std::ostream& DiagnosticsReporter::default_err_stream() {
    return std::cerr;
}

std::string DiagnosticsReporter::format_error(const std::exception& err,
                                              const yv::Hints& hints) const {
    // Используем yv::Error и штатный построитель цепочек ошибок с учётом цветов.
    yv::Error base(err.what());
    yv::ErrorOptions opts;
    opts.level = "error";
    opts.ansi_color = "31";

    bool use_color = false;
    if (color_ == yv::ColorChoice::Always) {
        use_color = true;
    } else if (color_ == yv::ColorChoice::Never) {
        use_color = false;
    } else {
        use_color = yv::use_color_stderr();
    }
    opts.color_enabled = use_color;

    std::string rendered = yv::format_error_chain_with_options(base, hints, opts);
    // Убрать завершающий перевод строки, если он есть (поток добавит свой).
    while (!rendered.empty() && (rendered.back() == '\n' || rendered.back() == '\r')) {
        rendered.pop_back();
    }
    return rendered;
}

std::string DiagnosticsReporter::format_error(const yv::Error& err) const {
    return format_error(static_cast<const std::exception&>(err), err.hints());
}

std::string DiagnosticsReporter::format_diagnostic(const yv::Diagnostic& diag) const {
    bool use_color = (color_ == yv::ColorChoice::Always) ||
                     (color_ == yv::ColorChoice::Auto && yv::use_color_stderr());
    std::string rendered = diag.to_string();
    // Если включён цвет, добавим цветовой префикс уровня.
    if (use_color && rendered.find("\x1b[") == std::string::npos) {
        std::string prefix = (diag.level == "warning")
                                 ? "\x1b[33mwarning\x1b[0m: "
                                 : "\x1b[31merror\x1b[0m: ";
        if (rendered.rfind("error:", 0) == 0) {
            rendered = prefix + rendered.substr(6);
            while (!rendered.empty() && rendered.front() == ' ') rendered.erase(0, 1);
        } else if (rendered.rfind("warning:", 0) == 0) {
            rendered = prefix + rendered.substr(8);
            while (!rendered.empty() && rendered.front() == ' ') rendered.erase(0, 1);
        }
    }
    return rendered;
}

void DiagnosticsReporter::print_error(const std::exception& err,
                                      const yv::Hints& hints,
                                      std::ostream& err_stream) const {
    err_stream << format_error(err, hints) << '\n';
}

void DiagnosticsReporter::print_error(const yv::Error& err,
                                      std::ostream& err_stream) const {
    err_stream << format_error(err) << '\n';
}

void DiagnosticsReporter::print_diagnostic(const yv::Diagnostic& diag,
                                           std::ostream& err_stream) const {
    err_stream << format_diagnostic(diag) << '\n';
}

void DiagnosticsReporter::print_warning(std::string_view message,
                                        std::ostream& err_stream) const {
    bool use_color = (color_ == yv::ColorChoice::Always) ||
                     (color_ == yv::ColorChoice::Auto && yv::use_color_stderr());
    if (use_color) {
        err_stream << "\x1b[33mwarning\x1b[0m: " << message << '\n';
    } else {
        err_stream << "warning: " << message << '\n';
    }
}

void DiagnosticsReporter::print_info(std::string_view message,
                                     std::ostream& err_stream) const {
    bool use_color = (color_ == yv::ColorChoice::Always) ||
                     (color_ == yv::ColorChoice::Auto && yv::use_color_stderr());
    if (use_color) {
        err_stream << "\x1b[36minfo\x1b[0m: " << message << '\n';
    } else {
        err_stream << "info: " << message << '\n';
    }
}

void DiagnosticsReporter::print_success(std::string_view message,
                                        std::ostream& out) const {
    bool use_color = (color_ == yv::ColorChoice::Always) ||
                     (color_ == yv::ColorChoice::Auto && yv::use_color_stdout());
    if (use_color) {
        out << "\x1b[32m" << message << "\x1b[0m\n";
    } else {
        out << message << '\n';
    }
}

int DiagnosticsReporter::exit_code(const ExitStatus& status) noexcept {
    return status.code();
}

ExitStatus DiagnosticsReporter::status_for_error(bool is_user_error) noexcept {
    return is_user_error ? ExitStatus::failure() : ExitStatus::error();
}

} // namespace yv::command_support
