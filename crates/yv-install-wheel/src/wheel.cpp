#include "yv/install_wheel/wheel.hpp"

#include "yv/distribution_filename.hpp"
#include "yv/extract.hpp"
#include "yv/flags.hpp"
#include "yv/fs.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pypi_types/metadata.hpp"
#include "yv/unix.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace yv::install {

// ============================================================================
// DistInfoName
// ============================================================================

fs::path DistInfoName::data_dir_name() const {
    std::string s = path.filename().string();
    static constexpr std::string_view kSuffix = ".dist-info";
    if (s.size() > kSuffix.size() &&
        s.compare(s.size() - kSuffix.size(), kSuffix.size(), kSuffix) == 0) {
        return s.substr(0, s.size() - kSuffix.size()) + ".data";
    }
    return s + ".data";
}

// ============================================================================
// WheelMetadata (parsing .dist-info/WHEEL)
// ============================================================================

namespace {

std::string lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string trim_ws(std::string_view sv) {
    size_t s = 0;
    while (s < sv.size() && (sv[s] == ' ' || sv[s] == '\t' || sv[s] == '\r')) ++s;
    size_t e = sv.size();
    while (e > s && (sv[e - 1] == ' ' || sv[e - 1] == '\t' || sv[e - 1] == '\r')) --e;
    return std::string(sv.substr(s, e - s));
}

bool parse_major_minor(std::string_view ver, int& out_major, int& out_minor) {
    auto dot = ver.find('.');
    if (dot == std::string_view::npos) return false;
    std::string_view maj = ver.substr(0, dot);
    std::string_view min = ver.substr(dot + 1);
    // Отсечь возможный .patch или суффикс
    auto dot2 = min.find('.');
    if (dot2 != std::string_view::npos) min = min.substr(0, dot2);
    if (maj.empty() || min.empty()) return false;
    for (char c : maj) {
        if (c < '0' || c > '9') return false;
    }
    for (char c : min) {
        if (c < '0' || c > '9') return false;
    }
    out_major = std::stoi(std::string(maj));
    out_minor = std::stoi(std::string(min));
    return true;
}

} // namespace

std::variant<WheelMetadata, std::string> WheelMetadata::parse(std::string_view content) {
    WheelMetadata meta;
    bool seen_root_is_purelib = false;
    std::istringstream iss{std::string(content)};
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == ' ' || line[0] == '\t') continue;
        auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = lower_ascii(trim_ws(line.substr(0, colon)));
        std::string val = trim_ws(line.substr(colon + 1));
        if (key == "wheel-version") {
            meta.wheel_version = val;
        } else if (key == "generator") {
            meta.generator = val;
        } else if (key == "root-is-purelib") {
            seen_root_is_purelib = true;
            std::string lv = lower_ascii(val);
            if (lv == "true") meta.root_is_purelib = true;
            else if (lv == "false") meta.root_is_purelib = false;
            else return std::string("The wheel is invalid: invalid Root-Is-Purelib value: ") + val;
        } else if (key == "tag") {
            if (!val.empty()) meta.tags.push_back(std::move(val));
        }
    }

    if (!meta.wheel_version.has_value()) {
        return std::string("The wheel is invalid: Missing Wheel-Version in `WHEEL` file");
    }
    if (!parse_major_minor(*meta.wheel_version, meta.major_version, meta.minor_version)) {
        return std::string("The wheel is invalid: Invalid Wheel-Version in `WHEEL` file: " +
                           *meta.wheel_version);
    }
    if (meta.major_version != 1) {
        return std::string("The wheel is invalid: Unsupported wheel major version (expected 1, got " +
                           *meta.wheel_version + ")");
    }
    if (!seen_root_is_purelib) {
        meta.root_is_purelib = true;
    }
    return meta;
}

// ============================================================================
// find_dist_info
// ============================================================================

std::variant<DistInfoName, std::string> find_dist_info(const fs::path& wheel_dir) {
    std::vector<fs::path> found;
    std::error_code ec;
    if (!fs::exists(wheel_dir, ec) || !fs::is_directory(wheel_dir, ec)) {
        return std::string("The wheel is invalid: Missing .dist-info directory");
    }
    for (const auto& entry : fs::directory_iterator(wheel_dir, ec)) {
        if (!entry.is_directory(ec)) continue;
        std::string name = entry.path().filename().string();
        if (name.size() > 10 &&
            lower_ascii(name.substr(name.size() - 10)) == ".dist-info") {
            found.push_back(entry.path().filename());
        }
    }
    if (found.empty()) {
        return std::string("The wheel is invalid: Missing .dist-info directory");
    }
    if (found.size() > 1) {
        std::sort(found.begin(), found.end());
        std::string list;
        for (size_t i = 0; i < found.size(); ++i) {
            if (i > 0) list += ", ";
            list += found[i].stem().string();
        }
        return std::string("The wheel is invalid: Multiple .dist-info directories found: ") + list;
    }
    return DistInfoName{found.front()};
}

// ============================================================================
// read_dist_info_from_wheel
// ============================================================================

std::variant<WheelDistInfoInfo, std::string> read_dist_info_from_wheel(const fs::path& wheel_path) {
    std::vector<yv::extract::ArchiveEntryInfo> entries;
    try {
        entries = yv::extract::list_entries(wheel_path);
    } catch (const std::exception& e) {
        return std::string("Failed to inspect wheel archive: ") + e.what();
    }

    std::vector<std::string> dist_dirs;
    for (const auto& entry : entries) {
        std::string path = entry.path;
        while (!path.empty() && path.front() == '/') path.erase(0, 1);
        auto slash = path.find('/');
        if (slash == std::string::npos) continue;
        std::string top = path.substr(0, slash);
        if (top.size() > 10 && lower_ascii(top.substr(top.size() - 10)) == ".dist-info") {
            if (std::find(dist_dirs.begin(), dist_dirs.end(), top) == dist_dirs.end()) {
                dist_dirs.push_back(top);
            }
        }
    }

    if (dist_dirs.empty()) {
        return std::string("The wheel is invalid: Missing .dist-info directory");
    }
    if (dist_dirs.size() > 1) {
        std::sort(dist_dirs.begin(), dist_dirs.end());
        std::string list;
        for (size_t i = 0; i < dist_dirs.size(); ++i) {
            if (i > 0) list += ", ";
            list += dist_dirs[i];
        }
        return std::string("The wheel is invalid: Multiple .dist-info directories found: ") + list;
    }

    WheelDistInfoInfo info;
    info.dist_info_dir = dist_dirs.front();
    auto read_opt = [&](const std::string& name) -> std::optional<std::string> {
        try {
            return yv::extract::read_file_from_archive(wheel_path, info.dist_info_dir + "/" + name);
        } catch (...) {
            return std::nullopt;
        }
    };
    info.metadata = read_opt("METADATA");
    info.wheel = read_opt("WHEEL");
    info.record = read_opt("RECORD");
    info.entry_points = read_opt("entry_points.txt");
    return info;
}

// ============================================================================
// unpack_wheel
// ============================================================================

void unpack_wheel(const fs::path& wheel_path, const fs::path& target_dir, bool validate) {
    fs::create_directories(target_dir);
    yv::extract::ExtractOptions opts;
    opts.preserve_permissions = true;
    opts.validate_paths = true;
    yv::extract::extract_zip(wheel_path, target_dir, opts);

    if (validate) {
        auto di = find_dist_info(target_dir);
        if (std::holds_alternative<std::string>(di)) {
            throw std::runtime_error(std::get<std::string>(di));
        }
        const auto& dist_info = std::get<DistInfoName>(di);
        fs::path wheel_file = target_dir / dist_info.path / "WHEEL";
        if (!fs::exists(wheel_file)) {
            throw std::runtime_error("The wheel is invalid: Missing `WHEEL` file in .dist-info");
        }
        {
            std::ifstream in(wheel_file, std::ios::binary);
            std::ostringstream oss;
            oss << in.rdbuf();
            auto parsed = WheelMetadata::parse(oss.str());
            if (std::holds_alternative<std::string>(parsed)) {
                throw std::runtime_error(std::get<std::string>(parsed));
            }
        }
        fs::path meta_file = target_dir / dist_info.path / "METADATA";
        if (!fs::exists(meta_file)) {
            throw std::runtime_error("The wheel is invalid: Missing `METADATA` file in .dist-info");
        }
    }
}

// ============================================================================
// Перенос .data/{purelib,platlib,headers,scripts,data}
// ============================================================================

namespace {

std::string read_text_or_empty(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

void write_bytes_file(const fs::path& p, std::string_view content) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("Failed to write file: " + p.string());
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.flush();
    if (!out) {
        throw std::runtime_error("Failed to flush file: " + p.string());
    }
}

/// Переписать shebang в `.data/scripts/<name>` (в том числе строку `#!python`).
std::string rewrite_data_script(const std::string& content,
                                const std::string& shebang) {
    if (content.empty() || content.size() < 2 || content[0] != '#' || content[1] != '!') {
        return content;
    }
    size_t nl = content.find('\n');
    std::string first_line = (nl == std::string::npos) ? content : content.substr(0, nl);
    std::string rest = (nl == std::string::npos) ? "" : content.substr(nl + 1);
    if (first_line.size() >= 2 &&
        lower_ascii(first_line.substr(0, 8)) == "#!python") {
        return shebang + rest;
    }
    return content;
}

void add_or_replace_record_entry(std::vector<RecordEntry>& record, RecordEntry entry) {
    record.erase(std::remove_if(record.begin(), record.end(),
                                [&](const RecordEntry& e) { return e.path == entry.path; }),
                 record.end());
    record.push_back(std::move(entry));
}

} // namespace

// ============================================================================
// install_unpacked_wheel / install_wheel
// ============================================================================

void install_unpacked_wheel(const Layout& layout,
                            const fs::path& unpacked_dir,
                            InstallOptions opts) {
    auto di_res = find_dist_info(unpacked_dir);
    if (std::holds_alternative<std::string>(di_res)) {
        throw std::runtime_error(std::get<std::string>(di_res));
    }
    const DistInfoName dist_info_name = std::get<DistInfoName>(di_res);
    const fs::path dist_info_dir = unpacked_dir / dist_info_name.path;

    // 1. Читаем и валидируем WHEEL
    fs::path wheel_file = dist_info_dir / "WHEEL";
    std::string wheel_text = read_text_or_empty(wheel_file);
    if (wheel_text.empty() && !fs::exists(wheel_file)) {
        throw std::runtime_error("The wheel is invalid: Missing `WHEEL` file");
    }
    auto wheel_meta_res = WheelMetadata::parse(wheel_text);
    if (std::holds_alternative<std::string>(wheel_meta_res)) {
        throw std::runtime_error(std::get<std::string>(wheel_meta_res));
    }
    const WheelMetadata wheel_meta = std::get<WheelMetadata>(wheel_meta_res);

    // 2. Читаем и валидируем METADATA
    fs::path metadata_file = dist_info_dir / "METADATA";
    std::string metadata_text = read_text_or_empty(metadata_file);
    if (!fs::exists(metadata_file)) {
        throw std::runtime_error("The wheel is invalid: Missing `METADATA` file");
    }
    std::string pkg_name_str;
    std::string pkg_version_str;
    try {
        auto meta10 = yv::pypi::Metadata10::parse_pkg_info(metadata_text);
        pkg_name_str = meta10.name.as_str();
        pkg_version_str = meta10.version;
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("The wheel is invalid: ") + e.what());
    }

    // Проверка соответствия имени/версии файла wheel (если запрошена и флаг не снят)
    if (opts.check_wheel_filename &&
        !yv::contains(yv::EnvironmentFlags::SKIP_WHEEL_FILENAME_CHECK)) {
        auto parsed_ver = yv::Version::try_parse(pkg_version_str);
        if (!parsed_ver.has_value()) {
            throw std::runtime_error("The wheel is invalid: Invalid version: " + pkg_version_str);
        }
        if (opts.expected_distribution.has_value()) {
            auto expected_norm = yv::PackageName::parse(*opts.expected_distribution).as_str();
            if (pkg_name_str != expected_norm) {
                throw std::runtime_error("The wheel is invalid: Mismatched package name: `" +
                                         pkg_name_str + "` does not match `" + expected_norm + "`");
            }
        }
        if (opts.expected_version.has_value()) {
            auto exp_ver = yv::Version::try_parse(*opts.expected_version);
            if (!exp_ver.has_value() ||
                (*parsed_ver != *exp_ver &&
                 *parsed_ver != exp_ver->without_local_copy())) {
                throw std::runtime_error("The wheel is invalid: Mismatched version: `" +
                                         pkg_version_str + "` does not match `" +
                                         *opts.expected_version + "`");
            }
        }
    }

    // 3. Целевой site-packages определяется по Root-Is-Purelib
    const fs::path site_packages =
        (wheel_meta.lib_kind() == LibKind::Pure) ? layout.scheme.purelib : layout.scheme.platlib;

    // 4. Читаем entry_points.txt
    auto ep_res = EntryPoints::read(dist_info_dir / "entry_points.txt", layout.python_version.second);
    if (std::holds_alternative<std::string>(ep_res)) {
        throw std::runtime_error(std::get<std::string>(ep_res));
    }
    const EntryPoints entry_points = std::get<EntryPoints>(ep_res);

    // 5. Связываем файлы wheel в site-packages
    InstallState state;
    state.hardlink_binaries = (opts.link_mode == LinkMode::Clone);
    link_wheel_files(opts.link_mode, site_packages, unpacked_dir, dist_info_name.path, state);

    // 6. Читаем исходный RECORD
    fs::path installed_dist_info = site_packages / dist_info_name.path;
    fs::path record_path = installed_dist_info / "RECORD";
    std::vector<RecordEntry> record;
    if (fs::exists(record_path)) {
        record = read_record_file(record_path, true);
    }

    // 7. Генерируем launcher-скрипты из entry_points.txt
    if (opts.generate_scripts && !entry_points.empty()) {
        fs::create_directories(layout.scheme.scripts);
        std::string shebang = format_shebang(layout.sys_executable, layout.os_name, opts.relocatable);
        for (const auto& [script, is_gui] : entry_points.iter_all()) {
            write_script_launcher(layout.scheme.scripts,
                                  script,
                                  layout.sys_executable,
                                  layout.os_name,
                                  is_gui,
                                  opts.relocatable);
            std::string script_fname = layout.is_windows() ? (script.name + ".exe") : script.name;
            fs::path script_path = layout.scheme.scripts / script_fname;
            RecordEntry re;
            std::error_code rel_ec;
            fs::path rel_script = fs::relative(script_path, site_packages, rel_ec);
            re.path = yv::fs_util::portable_display(
                (!rel_ec && !rel_script.empty()) ? rel_script : script_path);
            re.hash = "sha256=" + sha256_file_base64url(script_path);
            std::error_code ec;
            re.size = fs::file_size(script_path, ec);
            add_or_replace_record_entry(record, std::move(re));
            (void)shebang;
        }
    }

    // 8. Обработка `.data` каталога (перенос purelib/platlib/headers/scripts/data)
    fs::path data_dir = site_packages / dist_info_name.data_dir_name().filename();
    if (fs::exists(data_dir) && fs::is_directory(data_dir)) {
        std::string shebang = format_shebang(layout.sys_executable, layout.os_name, opts.relocatable);
        // Двухпроходный перенос: сначала purelib/platlib (чтобы скрипты могли ссылаться на файлы)
        const std::vector<std::string> categories = {
            "purelib", "platlib", "headers", "scripts", "data"
        };
        for (const auto& cat : categories) {
            fs::path cat_dir = data_dir / cat;
            std::error_code ec;
            if (!fs::exists(cat_dir, ec)) continue;
            if (!fs::is_directory(cat_dir, ec)) {
                throw std::runtime_error("The wheel is invalid: Expected a directory at `" +
                                         cat_dir.string() + "`");
            }
            fs::path dest_root;
            if (cat == "purelib" || cat == "platlib") {
                dest_root = site_packages;
            } else if (cat == "headers") {
                dest_root = layout.scheme.headers.empty() ? layout.scheme.include
                                                          : layout.scheme.headers;
            } else if (cat == "scripts") {
                dest_root = layout.scheme.scripts;
            } else if (cat == "data") {
                dest_root = layout.scheme.data;
            }
            if (dest_root.empty()) continue;
            fs::create_directories(dest_root);

            for (const auto& entry : fs::recursive_directory_iterator(cat_dir, ec)) {
                fs::path rel = fs::relative(entry.path(), cat_dir, ec);
                if (ec || rel.empty()) continue;
                fs::path dst = dest_root / rel;
                if (entry.is_directory(ec)) {
                    fs::create_directories(dst, ec);
                    continue;
                }
                fs::create_directories(dst.parent_path(), ec);
                if (cat == "scripts") {
                    std::string content = read_text_or_empty(entry.path());
                    if (content.size() >= 2 && content[0] == '#' && content[1] == '!') {
                        content = rewrite_data_script(content, shebang);
                        write_bytes_file(dst, content);
                    } else {
                        fs::copy_file(entry.path(), dst, fs::copy_options::overwrite_existing, ec);
                    }
                    yv::fs_util::make_executable(dst);
                } else {
                    fs::copy_file(entry.path(), dst, fs::copy_options::overwrite_existing, ec);
                }
                if (ec) {
                    throw std::runtime_error("Failed to move data file `" + entry.path().string() +
                                             "` to `" + dst.string() + "`: " + ec.message());
                }
                RecordEntry re;
                std::error_code rel_ec;
                fs::path rel_dst = fs::relative(dst, site_packages, rel_ec);
                re.path = yv::fs_util::portable_display(
                    (!rel_ec && !rel_dst.empty()) ? rel_dst : dst);
                re.hash = "sha256=" + sha256_file_base64url(dst);
                std::error_code sz_ec;
                re.size = fs::file_size(dst, sz_ec);
                add_or_replace_record_entry(record, std::move(re));
            }
        }
        // 2.e Удаляем пустой `.data` каталог и устаревшие записи `.data/...` из RECORD
        const std::string data_prefix = data_dir.filename().string() + "/";
        record.erase(std::remove_if(record.begin(), record.end(),
                                    [&](const RecordEntry& e) {
                                        return e.path.starts_with(data_prefix);
                                    }),
                     record.end());
        fs::remove_all(data_dir);
    }

    // 9. Метаданные установщика (INSTALLER, REQUESTED, direct_url.json)
    if (opts.installer_metadata != InstallerMetadata::Disabled) {
        // INSTALLER
        if (!opts.installer.empty()) {
            fs::path installer_path = installed_dist_info / "INSTALLER";
            write_bytes_file(installer_path, opts.installer + "\n");
            RecordEntry re;
            re.path = yv::fs_util::portable_display(dist_info_name.path / "INSTALLER");
            re.hash = "sha256=" + sha256_file_base64url(installer_path);
            std::error_code ec;
            re.size = fs::file_size(installer_path, ec);
            add_or_replace_record_entry(record, std::move(re));
        }
        // REQUESTED
        bool requested = (opts.installer_metadata == InstallerMetadata::Direct);
        update_requested_marker(site_packages, dist_info_name.path, requested, record);
        // direct_url.json (PEP 610)
        if (opts.direct_url.has_value()) {
            fs::path du_path = installed_dist_info / "direct_url.json";
            std::string json_str = opts.direct_url->to_string_json();
            write_bytes_file(du_path, json_str);
            RecordEntry re;
            re.path = yv::fs_util::portable_display(dist_info_name.path / "direct_url.json");
            re.hash = "sha256=" + sha256_file_base64url(du_path);
            std::error_code ec;
            re.size = fs::file_size(du_path, ec);
            add_or_replace_record_entry(record, std::move(re));
        }
    }

    // 10. Записываем обновлённый RECORD (и гарантируем запись пустой для самого RECORD)
    std::string record_self = yv::fs_util::portable_display(dist_info_name.path / "RECORD");
    bool has_self = false;
    for (auto& e : record) {
        if (e.path == record_self) {
            e.hash.reset();
            e.size.reset();
            has_self = true;
            break;
        }
    }
    if (!has_self) {
        record.push_back(RecordEntry{record_self, std::nullopt, std::nullopt});
    }
    write_record_at(installed_dist_info, std::move(record));

    // 11. Опциональная компиляция байткода (без std::system!)
    if (opts.compile_bytecode && !layout.sys_executable.empty()) {
        yv::unix_util::SubprocessOptions sp_opts;
        sp_opts.capture_stdout = true;
        sp_opts.capture_stderr = true;
        sp_opts.timeout_ms = 60000;
        std::vector<std::string> argv = {
            layout.sys_executable.string(),
            "-m", "compileall", "-q",
            site_packages.string()
        };
        auto res = yv::unix_util::run_subprocess(argv, sp_opts);
        if (res.exec_failed) {
            throw std::runtime_error("Failed to launch Python for bytecode compilation: " +
                                     res.error_message);
        }
    }
}

void install_wheel(const Layout& layout,
                   const fs::path& wheel_path,
                   InstallOptions opts) {
    if (opts.from_zip) {
        // Распаковываем во временный каталог рядом с site-packages (или системный temp)
        fs::path tmp_base = layout.scheme.platlib.empty() ? fs::temp_directory_path()
                                                          : layout.scheme.platlib;
        fs::create_directories(tmp_base);
        fs::path tmp_dir = yv::fs_util::tempfile_in(tmp_base);
        fs::create_directories(tmp_dir);
        struct Cleanup {
            fs::path p;
            ~Cleanup() {
                std::error_code ec;
                fs::remove_all(p, ec);
            }
        } cleanup{tmp_dir};

        unpack_wheel(wheel_path, tmp_dir, /*validate=*/true);
        install_unpacked_wheel(layout, tmp_dir, std::move(opts));
    } else {
        install_unpacked_wheel(layout, wheel_path, std::move(opts));
    }
}

} // namespace yv::install
