// Совместимый фасад yv::install (WheelName, WheelScript, WheelInstaller, Linker)
// Построено поверх модульных движков record/script/linker/wheel/uninstall
// Без std::system() и popen()!

#include "yv/install_wheel.hpp"
#include "yv/normalize.hpp"

#include "yv/fs.hpp"
#include "yv/unix.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace yv::install {

// ============================================================================
// WheelName
// ============================================================================

std::optional<WheelName> WheelName::parse(std::string_view filename) {
    std::string_view base = filename;
    // Отсечь возможный путь: оставить только имя файла
    if (auto slash = base.rfind('/'); slash != std::string_view::npos) {
        base.remove_prefix(slash + 1);
    }
    if (base.ends_with(".whl")) {
        base.remove_suffix(4);
    }

    std::vector<std::string> parts;
    size_t pos = 0;
    while (pos <= base.size()) {
        auto dash = base.find('-', pos);
        if (dash == std::string_view::npos) {
            parts.emplace_back(base.substr(pos));
            break;
        }
        parts.emplace_back(base.substr(pos, dash - pos));
        pos = dash + 1;
    }

    if (parts.size() < 4) return std::nullopt;

    WheelName wn;
    wn.platform_tag = parts.back();
    parts.pop_back();
    wn.abi_tag = parts.back();
    parts.pop_back();
    wn.python_tag = parts.back();
    parts.pop_back();

    if (parts.size() < 2) return std::nullopt;

    // Опциональный build tag: начинается с цифры
    if (parts.size() >= 3 && !parts.back().empty() &&
        std::isdigit(static_cast<unsigned char>(parts.back()[0]))) {
        wn.build_tag = parts.back();
        parts.pop_back();
    }

    wn.version = parts.back();
    parts.pop_back();

    std::ostringstream name_oss;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) name_oss << '-';
        name_oss << parts[i];
    }
    wn.distribution = name_oss.str();
    return wn;
}

std::string WheelName::to_string() const {
    std::ostringstream oss;
    oss << distribution << "-" << version;
    if (!build_tag.empty()) oss << "-" << build_tag;
    oss << "-" << python_tag << "-" << abi_tag << "-" << platform_tag << ".whl";
    return oss.str();
}

// ============================================================================
// WheelScript
// ============================================================================

void WheelScript::install(const std::string& bin_dir) const {
    ScriptEntry entry{name, module, function};
    fs::path python_exe = "python3";
#if defined(_WIN32)
    constexpr std::string_view os_name = "nt";
#else
    constexpr std::string_view os_name = "posix";
#endif
    write_script_launcher(fs::path(bin_dir),
                          entry,
                          python_exe,
                          os_name,
                          !gui_script.empty(),
                          /*relocatable=*/false);
}

void WheelScript::uninstall(const std::string& bin_dir) const {
#if defined(_WIN32)
    constexpr std::string_view os_name = "nt";
#else
    constexpr std::string_view os_name = "posix";
#endif
    remove_script_launcher(fs::path(bin_dir), name, os_name);
}

// ============================================================================
// WheelInstaller
// ============================================================================

bool WheelInstaller::install(const std::string& wheel_path,
                             const std::string& target_dir,
                             bool generate_scripts,
                             bool compile_pyc) {
    std::error_code ec;
    fs::path target(target_dir);
    fs::create_directories(target, ec);

    // Если target_dir выглядит как venv-префикс (есть подкаталог lib/pythonX.Y/site-packages),
    // определяем полную схему установки; иначе считаем target_dir каталогом site-packages.
    fs::path site_packages = target;
    fs::path scripts_dir = target / "bin";
    fs::path headers_dir;
    fs::path data_dir = target;

    bool detected_venv = false;
    if (fs::is_directory(target / "lib", ec)) {
        for (const auto& lib_entry : fs::directory_iterator(target / "lib", ec)) {
            std::string lname = lib_entry.path().filename().string();
            if (lname.starts_with("python") && lib_entry.is_directory(ec)) {
                site_packages = lib_entry.path() / "site-packages";
                fs::create_directories(site_packages, ec);
                if (fs::is_directory(target / "bin", ec)) {
                    scripts_dir = target / "bin";
                } else {
                    scripts_dir = target;
                }
                headers_dir = target / "include" / lname;
                data_dir = target;
                detected_venv = true;
                break;
            }
        }
    }
    if (!detected_venv) {
        if (fs::is_directory(target / "bin", ec)) {
            scripts_dir = target / "bin";
            data_dir = target;
        } else {
            scripts_dir = target;
            data_dir = target;
        }
    }

    // Разбираем имя wheel для проверки / учёта
    auto wn = WheelName::parse(wheel_path);
    if (wn) {
        last_dist_name_ = wn->distribution;
        last_dist_version_ = wn->version;
    }

    try {
        Layout layout;
        layout.sys_executable = "python3";
        layout.python_version = {3, 12};
#if defined(_WIN32)
        layout.os_name = "nt";
#else
        layout.os_name = "posix";
#endif
        layout.scheme.purelib = site_packages;
        layout.scheme.platlib = site_packages;
        layout.scheme.scripts = scripts_dir;
        layout.scheme.data = data_dir;
        layout.scheme.include = headers_dir;
        layout.scheme.headers = headers_dir;

        InstallOptions opts;
        opts.from_zip = true;
        opts.relocatable = false;
        opts.link_mode = LinkMode::Copy;
        opts.installer_metadata = InstallerMetadata::Disabled;
        opts.generate_scripts = generate_scripts;
        opts.compile_bytecode = compile_pyc && detected_venv;
        if (wn.has_value()) {
            opts.check_wheel_filename = false;
        }

        install_wheel(layout, fs::path(wheel_path), std::move(opts));
    } catch (const std::exception& e) {
        (void)e;
        return false;
    }
    return true;
}

bool WheelInstaller::uninstall(const std::string& dist_name,
                               const std::string& target_dir) {
    std::error_code ec;
    fs::path target(target_dir);
    if (!fs::exists(target, ec)) return false;

    // Ищем каталог `<dist_name>-*.dist-info` с учётом PEP 503 нормализации имён
    const std::string norm_target = yv::PackageName::normalize(dist_name);
    for (const auto& entry : fs::directory_iterator(target, ec)) {
        if (!entry.is_directory(ec)) continue;
        std::string fname = entry.path().filename().string();
        if (!fname.ends_with(".dist-info")) continue;
        auto dash = fname.find('-');
        if (dash == std::string::npos) continue;
        if (yv::PackageName::normalize(fname.substr(0, dash)) == norm_target) {
            try {
                uninstall_wheel(entry.path());
                return true;
            } catch (...) {
                // Фоллбэк на прямое удаление, если RECORD повреждён
                std::error_code rm_ec;
                fs::remove_all(entry.path(), rm_ec);
                return !rm_ec;
            }
        }
    }
    return false;
}

std::vector<std::string> WheelInstaller::get_installed_files(
    const std::string& dist_name, const std::string& target_dir) const {
    std::vector<std::string> files;
    std::error_code ec;
    fs::path target(target_dir);
    if (!fs::exists(target, ec)) return files;

    // Сначала пробуем прочитать RECORD из подходящего `.dist-info` с учётом нормализации
    const std::string norm_target = yv::PackageName::normalize(dist_name);
    for (const auto& entry : fs::directory_iterator(target, ec)) {
        if (!entry.is_directory(ec)) continue;
        std::string fname = entry.path().filename().string();
        if (!fname.ends_with(".dist-info")) continue;
        auto dash = fname.find('-');
        if (dash == std::string::npos) continue;
        if (yv::PackageName::normalize(fname.substr(0, dash)) == norm_target) {
            fs::path record_path = entry.path() / "RECORD";
            if (fs::exists(record_path, ec)) {
                auto entries = read_record_file(record_path, true);
                for (const auto& re : entries) {
                    if (auto full = resolve_record_path(target, re.path)) {
                        files.push_back(full->string());
                    }
                }
                return files;
            }
        }
    }

    // Фоллбэк: рекурсивный обход
    for (const auto& entry : fs::recursive_directory_iterator(target, ec)) {
        std::string p = entry.path().string();
        if (p.find(dist_name) != std::string::npos) {
            files.push_back(std::move(p));
        }
    }
    return files;
}

bool WheelInstaller::unpack_wheel_legacy(const std::string& wheel_path,
                                         const std::string& target_dir) {
    return install(wheel_path, target_dir, false, false);
}

bool WheelInstaller::install_data_legacy(const std::string& src_dir,
                                         const std::string& target_dir) {
    std::error_code ec;
    if (!fs::exists(src_dir, ec)) return false;
    for (const auto& entry : fs::recursive_directory_iterator(src_dir, ec)) {
        fs::path rel = fs::relative(entry.path(), src_dir, ec);
        if (ec) continue;
        fs::path dst = fs::path(target_dir) / rel;
        if (entry.is_directory(ec)) {
            fs::create_directories(dst, ec);
        } else {
            fs::create_directories(dst.parent_path(), ec);
            fs::copy_file(entry.path(), dst, fs::copy_options::overwrite_existing, ec);
        }
    }
    return !ec;
}

bool WheelInstaller::generate_wheel_scripts_legacy(const std::string& /*target_dir*/,
                                                   const std::string& /*bin_dir*/) {
    return true;
}

bool WheelInstaller::compile_python_files_legacy(const std::string& target_dir) {
    // Безопасный вызов без std::system()
    yv::unix_util::SubprocessOptions opts;
    opts.capture_stdout = true;
    opts.capture_stderr = true;
    opts.timeout_ms = 60000;
    std::vector<std::string> argv = {"python3", "-m", "compileall", "-q", target_dir};
    auto res = yv::unix_util::run_subprocess(argv, opts);
    return !res.exec_failed;
}

// ============================================================================
// Linker (совместимый фасад)
// ============================================================================

bool Linker::link(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    if (fs::exists(dst, ec)) {
        fs::remove_all(dst, ec);
    }
    switch (mode_) {
        case Mode::Clone: return clone(src, dst);
        case Mode::Copy:
            if (fs::is_directory(src, ec)) return copy_dir(src, dst);
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
            return !ec;
        case Mode::Hardlink: return hardlink_file(src, dst);
        case Mode::Symlink: return symlink_file(src, dst);
    }
    return false;
}

bool Linker::clone(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::copy(src, dst,
             fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    return !ec;
}

bool Linker::copy_dir(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::copy(src, dst,
             fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    return !ec;
}

bool Linker::hardlink_file(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::create_hard_link(src, dst, ec);
    return !ec;
}

bool Linker::symlink_file(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::create_symlink(fs::absolute(src, ec), dst, ec);
    return !ec;
}

} // namespace yv::install
