#include "yv/installer/installer.hpp"

#include "yv/fs.hpp"
#include "yv/unix.hpp"
#include "yv/warnings.hpp"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

namespace yv::installer {

namespace {

// Прочитать схему путей (purelib / platlib / scripts / data / headers) из каталога site-packages.
yv::pypi::Scheme infer_scheme_from_site_packages(const fs::path& site_packages) {
    yv::pypi::Scheme scheme;
    scheme.purelib = site_packages;
    scheme.platlib = site_packages;
    scheme.headers = site_packages / "include";

    // site-packages обычно расположен в <venv>/lib/pythonX.Y/site-packages
    fs::path py_dir = site_packages.parent_path();      // lib/pythonX.Y
    fs::path lib_dir = py_dir.parent_path();            // lib
    fs::path prefix = lib_dir.parent_path();            // <venv>
    if (!prefix.empty() && fs::exists(prefix)) {
        scheme.scripts = prefix / "bin";
        scheme.data = prefix;
    } else {
        scheme.scripts = site_packages / "bin";
        scheme.data = site_packages.parent_path();
    }
    return scheme;
}

// Нормализовать путь к распакованному wheel или архиву в список кандидатов для install_wheel.
fs::path resolve_wheel_source(const fs::path& path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) return path;
    if (fs::is_regular_file(path, ec) && path.extension() == ".whl") {
        return path;
    }
    if (fs::is_directory(path, ec)) {
        // Может быть распакованным wheel (содержит *.dist-info) или кэшированным архивом
        for (const auto& e : fs::directory_iterator(path, ec)) {
            if (e.is_directory(ec) && e.path().filename().string().ends_with(".dist-info")) {
                return path;
            }
        }
    }
    return path;
}

} // namespace

// ============================================================================
// compile_tree — компиляция байткода (.pyc) через безопасный run_subprocess
// ============================================================================

CompileResult compile_tree(const fs::path& python_exe,
                           const fs::path& root_dir,
                           int timeout_ms) {
    CompileResult res;
    std::error_code ec;
    if (root_dir.empty() || !fs::exists(root_dir, ec) || !fs::is_directory(root_dir, ec)) {
        res.ok = true;
        return res;
    }

    // Подсчитываем .py файлы для отчёта
    for (const auto& e : fs::recursive_directory_iterator(
             root_dir, fs::directory_options::skip_permission_denied, ec)) {
        if (e.is_regular_file(ec) && e.path().extension() == ".py") {
            ++res.compiled_files;
        }
    }
    if (res.compiled_files == 0) {
        res.ok = true;
        res.exit_code = 0;
        return res;
    }

    std::vector<std::string> argv;
    argv.push_back(python_exe.empty() ? "python3" : python_exe.string());
    argv.push_back("-m");
    argv.push_back("compileall");
    argv.push_back("-q");
    argv.push_back(root_dir.string());

    yv::unix_util::SubprocessOptions opts;
    opts.timeout_ms = timeout_ms;
    opts.capture_stdout = true;
    opts.capture_stderr = true;

    yv::unix_util::SubprocessResult proc;
    try {
        proc = yv::unix_util::run_subprocess(argv, opts);
    } catch (const std::exception& e) {
        res.ok = false;
        res.exit_code = -1;
        res.stderr_str = e.what();
        yv::warn_user("Failed to compile bytecode for `" + root_dir.string() + "`: " + e.what());
        return res;
    }

    res.exit_code = proc.exit_code;
    res.stdout_str = proc.stdout_str;
    res.stderr_str = proc.stderr_str;
    res.ok = proc.ok();
    if (!res.ok) {
        std::string detail = !proc.stderr_str.empty() ? proc.stderr_str : proc.error_message;
        yv::warn_user("Failed to compile bytecode for `" + root_dir.string() + "`: " + detail);
    }
    return res;
}

bool compile_tree_ok(const fs::path& python_exe,
                     const fs::path& root_dir,
                     int timeout_ms) {
    return compile_tree(python_exe, root_dir, timeout_ms).ok;
}

// ============================================================================
// Installer
// ============================================================================

Installer::Installer(yv::install::Layout layout, InstallConfig config)
    : layout_(std::move(layout)), config_(std::move(config)) {}

void Installer::emit_progress(InstallEventKind kind,
                              const std::string& name,
                              const std::string& version,
                              const std::string& message) const {
    if (!config_.progress) return;
    InstallEvent ev;
    ev.kind = kind;
    ev.package_name = name;
    ev.version = version;
    ev.message = message;
    config_.progress(ev);
}

yv::dist::CachedDist Installer::cached_from_wheel_path(
    const fs::path& wheel_path,
    const std::string& dist_name,
    const std::string& version) const {
    fs::path src = resolve_wheel_source(wheel_path);
    yv::Version ver = yv::Version::try_parse(version).value_or(yv::Version::parse("0.0.0"));
    return yv::dist::CachedDist::registry(dist_name, ver, src);
}

InstallReport Installer::install(
    const std::vector<yv::dist::CachedDist>& distributions) {
    InstallReport report;
    if (distributions.empty()) return report;

    std::atomic<std::size_t> next_index{0};
    std::atomic<std::size_t> installed{0};
    std::atomic<std::size_t> failed{0};
    std::mutex report_mtx;
    std::vector<std::string> errors;

    const std::size_t total = distributions.size();
    std::size_t workers = config_.num_threads;
    if (workers == 0) {
        unsigned hc = std::thread::hardware_concurrency();
        workers = hc > 0 ? static_cast<std::size_t>(hc) : 1u;
    }
    workers = std::max<std::size_t>(1, std::min(workers, total));

    auto worker_fn = [&]() {
        while (true) {
            std::size_t idx = next_index.fetch_add(1, std::memory_order_relaxed);
            if (idx >= total) break;

            const auto& cdist = distributions[idx];
            const std::string name = cdist.name();
            const std::string ver = cdist.version().to_string();
            const fs::path src = resolve_wheel_source(cdist.path_value());

            emit_progress(InstallEventKind::Installing, name, ver);

            try {
                yv::install::InstallOptions opts;
                opts.relocatable = false;
                opts.link_mode = config_.link_mode;
                opts.installer_metadata = config_.installer_name.empty()
                                              ? yv::install::InstallerMetadata::Disabled
                                              : yv::install::InstallerMetadata::Direct;
                opts.installer = config_.installer_name;
                opts.compile_bytecode = false; // Байткод компилируем отдельно по дереву
                opts.generate_scripts = config_.generate_scripts;

                std::error_code ec;
                if (fs::is_directory(src, ec)) {
                    opts.from_zip = false;
                    yv::install::install_unpacked_wheel(layout_, src, opts);
                } else {
                    opts.from_zip = true;
                    yv::install::install_wheel(layout_, src, opts);
                }

                // Опциональная компиляция байткода всего site-packages,
                // если запрошена в конфигурации (делается один раз на пакет).
                if (config_.compile_bytecode && !layout_.sys_executable.empty()) {
                    compile_tree(layout_.sys_executable,
                                 layout_.scheme.purelib,
                                 config_.compile_timeout_ms);
                }

                installed.fetch_add(1, std::memory_order_relaxed);
                emit_progress(InstallEventKind::Installed, name, ver);
            } catch (const std::exception& e) {
                failed.fetch_add(1, std::memory_order_relaxed);
                emit_progress(InstallEventKind::Failed, name, ver, e.what());
                std::lock_guard<std::mutex> lk(report_mtx);
                errors.push_back("Failed to install `" + name + "` (" + ver + "): " + e.what());
            } catch (...) {
                failed.fetch_add(1, std::memory_order_relaxed);
                emit_progress(InstallEventKind::Failed, name, ver, "unknown error");
                std::lock_guard<std::mutex> lk(report_mtx);
                errors.push_back("Failed to install `" + name + "` (" + ver + "): unknown error");
            }
        }
    };

    if (workers <= 1) {
        worker_fn();
    } else {
        std::vector<std::thread> threads;
        threads.reserve(workers);
        for (std::size_t w = 0; w < workers; ++w) {
            threads.emplace_back(worker_fn);
        }
        for (auto& t : threads) t.join();
    }

    report.installed_count = installed.load();
    report.failed_count = failed.load();
    report.errors = std::move(errors);
    return report;
}

InstallReport Installer::uninstall(
    const std::vector<yv::dist::InstalledDist>& distributions) {
    InstallReport report;
    if (distributions.empty()) return report;

    std::atomic<std::size_t> next_index{0};
    std::atomic<std::size_t> uninstalled{0};
    std::atomic<std::size_t> failed{0};
    std::mutex report_mtx;
    std::vector<std::string> errors;

    const std::size_t total = distributions.size();
    std::size_t workers = config_.num_threads;
    if (workers == 0) {
        unsigned hc = std::thread::hardware_concurrency();
        workers = hc > 0 ? static_cast<std::size_t>(hc) : 1u;
    }
    workers = std::max<std::size_t>(1, std::min(workers, total));

    auto worker_fn = [&]() {
        while (true) {
            std::size_t idx = next_index.fetch_add(1, std::memory_order_relaxed);
            if (idx >= total) break;

            const auto& dist = distributions[idx];
            const std::string name = dist.name();
            const std::string ver = dist.version().to_string();

            emit_progress(InstallEventKind::Uninstalling, name, ver);

            try {
                if (dist.is_egg_info()) {
                    yv::install::uninstall_egg(dist.path());
                } else if (dist.is_legacy_editable()) {
                    yv::install::uninstall_legacy_editable(dist.path(), std::nullopt);
                } else {
                    // Для registry/direct_url это .dist-info каталог
                    fs::path dist_info = dist.dist_info().value_or(dist.path());
                    yv::install::uninstall_wheel(
                        dist_info, layout_.is_windows() ? "nt" : "posix");
                }

                uninstalled.fetch_add(1, std::memory_order_relaxed);
                emit_progress(InstallEventKind::Uninstalled, name, ver);
            } catch (const std::exception& e) {
                failed.fetch_add(1, std::memory_order_relaxed);
                emit_progress(InstallEventKind::Failed, name, ver, e.what());
                std::lock_guard<std::mutex> lk(report_mtx);
                errors.push_back("Failed to uninstall `" + name + "` (" + ver + "): " + e.what());
            } catch (...) {
                failed.fetch_add(1, std::memory_order_relaxed);
                emit_progress(InstallEventKind::Failed, name, ver, "unknown error");
                std::lock_guard<std::mutex> lk(report_mtx);
                errors.push_back("Failed to uninstall `" + name + "` (" + ver + "): unknown error");
            }
        }
    };

    if (workers <= 1) {
        worker_fn();
    } else {
        std::vector<std::thread> threads;
        threads.reserve(workers);
        for (std::size_t w = 0; w < workers; ++w) {
            threads.emplace_back(worker_fn);
        }
        for (auto& t : threads) t.join();
    }

    report.uninstalled_count = uninstalled.load();
    report.failed_count = failed.load();
    report.errors = std::move(errors);
    return report;
}

InstallReport Installer::execute(const Plan& plan) {
    InstallReport combined;

    // 1. Удаляем переустанавливаемые дистрибутивы перед установкой новых версий
    if (!plan.reinstalls.empty()) {
        auto r1 = uninstall(plan.reinstalls);
        combined.uninstalled_count += r1.uninstalled_count;
        combined.failed_count += r1.failed_count;
        combined.errors.insert(combined.errors.end(), r1.errors.begin(), r1.errors.end());
    }

    // 2. Устанавливаем готовые дистрибутивы из кэша
    if (!plan.cached.empty()) {
        auto r2 = install(plan.cached);
        combined.installed_count += r2.installed_count;
        combined.failed_count += r2.failed_count;
        combined.errors.insert(combined.errors.end(), r2.errors.begin(), r2.errors.end());
    }

    // 3. Удаляем лишние дистрибутивы
    if (!plan.extraneous.empty()) {
        auto r3 = uninstall(plan.extraneous);
        combined.uninstalled_count += r3.uninstalled_count;
        combined.failed_count += r3.failed_count;
        combined.errors.insert(combined.errors.end(), r3.errors.begin(), r3.errors.end());
    }

    // 4. Опциональная компиляция байткода после пакетной установки
    if (config_.compile_bytecode && combined.installed_count > 0 &&
        !layout_.sys_executable.empty()) {
        compile_tree(layout_.sys_executable,
                     layout_.scheme.purelib,
                     config_.compile_timeout_ms);
    }

    return combined;
}

InstallReport Installer::install_wheel_file(const fs::path& wheel_path,
                                            const std::string& dist_name,
                                            const std::string& version) {
    std::vector<yv::dist::CachedDist> dists;
    dists.push_back(cached_from_wheel_path(wheel_path, dist_name, version));
    return install(dists);
}

InstallReport Installer::uninstall_package(const std::string& dist_name) {
    InstallReport report;
    fs::path sp = layout_.scheme.purelib;
    std::error_code ec;
    if (!fs::exists(sp, ec) || !fs::is_directory(sp, ec)) {
        report.failed_count = 1;
        report.errors.push_back("site-packages directory does not exist: " + sp.string());
        return report;
    }

    std::string norm = yv::PackageName::normalize(dist_name);
    for (const auto& entry : fs::directory_iterator(sp, ec)) {
        const std::string fn = entry.path().filename().string();
        std::string stem;
        if (fn.ends_with(".dist-info")) {
            stem = fn.substr(0, fn.size() - 10);
        } else if (fn.ends_with(".egg-info")) {
            stem = fn.substr(0, fn.size() - 9);
        } else {
            continue;
        }
        std::string cand = (stem.rfind('-') != std::string::npos)
                               ? stem.substr(0, stem.rfind('-'))
                               : stem;
        if (yv::PackageName::normalize(cand) != norm) continue;

        try {
            if (fn.ends_with(".dist-info")) {
                yv::install::uninstall_wheel(entry.path(), layout_.is_windows() ? "nt" : "posix");
            } else {
                yv::install::uninstall_egg(entry.path());
            }
            ++report.uninstalled_count;
        } catch (const std::exception& e) {
            ++report.failed_count;
            report.errors.push_back("Failed to uninstall `" + dist_name + "`: " + e.what());
        }
    }
    return report;
}

} // namespace yv::installer
