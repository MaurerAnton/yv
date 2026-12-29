#include "yv/installer/site_packages.hpp"

#include "yv/distribution_filename.hpp"
#include "yv/pypi_types/direct_url.hpp"
#include "yv/pypi_types/metadata.hpp"
#include "yv/warnings.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace yv::installer {

namespace {

// Прочитать текстовый файл целиком (возвращает nullopt при ошибке).
std::optional<std::string> read_text_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

std::string trim_whitespace(std::string_view s) {
    std::size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    std::size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return std::string(s.substr(start, end - start));
}

std::string normalize_key(std::string_view name) {
    if (auto pkg = yv::PackageName::try_parse(name); pkg.has_value()) {
        return pkg->as_str();
    }
    return yv::PackageName::normalize(name);
}

// Проверить, содержит ли requires_python несовместимое НИЖНЕЕ ограничение
// (верхние границы Python игнорируются, как в uv).
bool requires_python_incompatible(const std::string& req_py,
                                  const yv::Version& python_version) {
    if (req_py.empty()) return false;
    try {
        auto specs = yv::VersionSpecifiers::parse(req_py);
        for (const auto& spec : specs) {
            auto op = spec.get_operator();
            // Верхние границы (<, <=, !=) с версиями Python игнорируются при проверке.
            if (op == yv::Operator::LessThan || op == yv::Operator::LessThanEqual ||
                op == yv::Operator::NotEqual || op == yv::Operator::NotEqualStar) {
                continue;
            }
            // Нижние границы и точные равенства обязаны включать текущий Python.
            if (!spec.contains(python_version)) {
                return true;
            }
        }
    } catch (...) {
        return false;
    }
    return false;
}

} // namespace

// ============================================================================
// SitePackagesDiagnostic::to_string
// ============================================================================

std::string SitePackagesDiagnostic::to_string() const {
    std::ostringstream oss;
    switch (kind) {
        case Kind::DuplicatePackage: {
            oss << "package `" << package << "` has multiple installed distributions";
            if (!paths.empty()) {
                oss << ": ";
                for (std::size_t i = 0; i < paths.size(); ++i) {
                    if (i > 0) oss << ", ";
                    oss << paths[i];
                }
            }
            break;
        }
        case Kind::MetadataUnavailable:
            oss << "metadata is unavailable for `" << package << "`";
            if (!paths.empty() && !paths[0].empty()) {
                oss << " at `" << paths[0] << "`";
            }
            break;
        case Kind::IncompatiblePythonVersion:
            oss << "package `" << package << "`" << (version.empty() ? "" : " (" + version + ")")
                << " requires Python `" << requires_python
                << "`, but the current Python is `" << detail << "`";
            break;
        case Kind::IncompatiblePlatform:
            oss << "package `" << package << "` is incompatible with the current platform";
            break;
        case Kind::TagsUnavailable:
            oss << "wheel tags are unavailable for `" << package << "`";
            if (!paths.empty() && !paths[0].empty()) {
                oss << " at `" << paths[0] << "`";
            }
            break;
        case Kind::MissingDependency:
            oss << "package `" << package << "` ("
                << (version.empty() ? "?" : version) << ") requires `" << requirement
                << "`, which is not installed";
            break;
        case Kind::IncompatibleDependency:
            oss << "package `" << package << "` ("
                << (version.empty() ? "?" : version) << ") requires `" << requirement
                << "`, but `" << installed_version << "` is installed";
            break;
    }
    return oss.str();
}

// ============================================================================
// SitePackages: конструкторы и сканирование
// ============================================================================

SitePackages::SitePackages(const fs::path& site_packages_or_venv) {
    *this = from_environment(site_packages_or_venv);
}

SitePackages::SitePackages(const yv::python::Interpreter& interpreter)
    : SitePackages(interpreter.site_packages()) {}

fs::path SitePackages::resolve_site_packages_dir(const fs::path& dir_or_venv) {
    std::error_code ec;
    if (dir_or_venv.empty() || !fs::exists(dir_or_venv, ec)) {
        return dir_or_venv;
    }
    if (!fs::is_directory(dir_or_venv, ec)) {
        return dir_or_venv;
    }

    // Если сам каталог уже является site-packages (содержит .dist-info / .egg-info / .pth)
    for (const auto& entry : fs::directory_iterator(dir_or_venv, ec)) {
        std::string name = entry.path().filename().string();
        if (name.ends_with(".dist-info") || name.ends_with(".egg-info")) {
            return dir_or_venv;
        }
    }

    // Поиск типичных путей venv: lib/pythonX.Y/site-packages или Lib/site-packages
    fs::path lib_dir = dir_or_venv / "lib";
    if (fs::exists(lib_dir, ec) && fs::is_directory(lib_dir, ec)) {
        std::vector<fs::path> candidates;
        for (const auto& entry : fs::directory_iterator(lib_dir, ec)) {
            if (entry.is_directory(ec)) {
                fs::path sp = entry.path() / "site-packages";
                if (fs::exists(sp, ec) && fs::is_directory(sp, ec)) {
                    candidates.push_back(sp);
                }
            }
        }
        if (!candidates.empty()) {
            std::sort(candidates.begin(), candidates.end());
            // Предпочитаем каталог с наибольшим количеством установленных пакетов
            fs::path best = candidates.front();
            std::size_t best_count = 0;
            for (const auto& cand : candidates) {
                std::size_t cnt = 0;
                for (const auto& e : fs::directory_iterator(cand, ec)) {
                    std::string n = e.path().filename().string();
                    if (n.ends_with(".dist-info") || n.ends_with(".egg-info")) ++cnt;
                }
                if (cnt >= best_count) {
                    best_count = cnt;
                    best = cand;
                }
            }
            return best;
        }
    }

    fs::path win_sp = dir_or_venv / "Lib" / "site-packages";
    if (fs::exists(win_sp, ec) && fs::is_directory(win_sp, ec)) {
        return win_sp;
    }

    // Резервный рекурсивный поиск каталога site-packages
    for (const auto& entry : fs::recursive_directory_iterator(
             dir_or_venv, fs::directory_options::skip_permission_denied, ec)) {
        if (entry.is_directory(ec) && entry.path().filename() == "site-packages") {
            return entry.path();
        }
    }
    return dir_or_venv;
}

SitePackages SitePackages::from_environment(const fs::path& venv_or_site_packages) {
    fs::path sp_dir = resolve_site_packages_dir(venv_or_site_packages);
    return from_site_packages_dir(sp_dir);
}

SitePackages SitePackages::from_site_packages_dir(const fs::path& site_packages_dir) {
    SitePackages sp;
    sp.site_packages_dir_ = site_packages_dir;
    scan_directory(site_packages_dir, sp);
    sp.rebuild_name_index();
    return sp;
}

void SitePackages::scan_directory(const fs::path& sp_dir, SitePackages& out) {
    std::error_code ec;
    if (sp_dir.empty() || !fs::exists(sp_dir, ec) || !fs::is_directory(sp_dir, ec)) {
        return;
    }

    // Сначала собираем .egg-link и .pth, чтобы не дублировать legacy editable из egg-info.
    std::vector<fs::path> dir_entries;
    std::vector<fs::path> file_entries;
    for (const auto& entry : fs::directory_iterator(sp_dir, ec)) {
        if (entry.is_directory(ec)) {
            dir_entries.push_back(entry.path());
        } else if (entry.is_regular_file(ec)) {
            file_entries.push_back(entry.path());
        }
    }
    std::sort(dir_entries.begin(), dir_entries.end());
    std::sort(file_entries.begin(), file_entries.end());

    // 1. Каталоги .dist-info
    for (const auto& dir : dir_entries) {
        const std::string name = dir.filename().string();
        if (!name.ends_with(".dist-info")) continue;

        std::string stem = name.substr(0, name.size() - 10);
        std::string dist_name;
        std::string dist_ver = "0.0.0";
        if (auto dash = stem.rfind('-'); dash != std::string::npos) {
            dist_name = stem.substr(0, dash);
            dist_ver = stem.substr(dash + 1);
        } else {
            dist_name = stem;
        }

        auto meta = read_core_metadata(dir);
        if (meta.has_value()) {
            if (!meta->name.empty()) dist_name = meta->name;
            if (!meta->version.empty()) dist_ver = meta->version;
        }

        yv::Version parsed_ver = yv::Version::try_parse(dist_ver).value_or(yv::Version::parse("0.0.0"));
        if (parsed_ver.to_string() == "0") parsed_ver = yv::Version::parse("0.0.0");

        fs::path direct_url_path = dir / "direct_url.json";
        if (fs::exists(direct_url_path, ec)) {
            try {
                auto du = yv::pypi::DirectUrl::read_from_path(direct_url_path);
                auto inst = yv::dist::InstalledDist::direct_url(dist_name, parsed_ver, dir, du);
                std::size_t idx = out.index_distribution(inst, meta);
                out.by_url_[std::string(du.url.as_str())].push_back(idx);
                if (du.subdirectory.has_value()) {
                    out.by_url_[du.to_url_string()].push_back(idx);
                }
                continue;
            } catch (...) {
                // При повреждённом direct_url.json откатываемся к обычному registry dist
            }
        }

        auto inst = yv::dist::InstalledDist::registry(dist_name, parsed_ver, dir);
        out.index_distribution(inst, std::move(meta));
    }

    // 2. Каталоги .egg-info
    for (const auto& dir : dir_entries) {
        const std::string name = dir.filename().string();
        if (!name.ends_with(".egg-info")) continue;

        std::string stem = name.substr(0, name.size() - 9);
        std::string dist_name = stem;
        std::optional<yv::Version> dist_ver;
        auto parsed = yv::filename::EggInfoFilename::parse_stem(stem);
        if (auto* egg = std::get_if<yv::filename::EggInfoFilename>(&parsed); egg != nullptr) {
            dist_name = egg->name.as_str();
            dist_ver = egg->version;
        } else if (auto dash = stem.rfind('-'); dash != std::string::npos) {
            dist_name = stem.substr(0, dash);
            dist_ver = yv::Version::try_parse(stem.substr(dash + 1));
        }

        auto meta = read_core_metadata(dir / "PKG-INFO");
        if (meta.has_value()) {
            if (!meta->name.empty()) dist_name = meta->name;
            if (!meta->version.empty()) dist_ver = yv::Version::try_parse(meta->version);
        }

        yv::Version ver = dist_ver.value_or(yv::Version::parse("0.0.0"));
        auto inst = yv::dist::InstalledDist::egg_info_directory(dist_name, ver, dir);
        out.index_distribution(inst, std::move(meta));
    }

    // 3. Файлы .egg-info
    for (const auto& file : file_entries) {
        const std::string name = file.filename().string();
        if (!name.ends_with(".egg-info")) continue;

        std::string stem = name.substr(0, name.size() - 9);
        std::string dist_name = stem;
        std::optional<yv::Version> dist_ver;
        auto parsed = yv::filename::EggInfoFilename::parse_stem(stem);
        if (auto* egg = std::get_if<yv::filename::EggInfoFilename>(&parsed); egg != nullptr) {
            dist_name = egg->name.as_str();
            dist_ver = egg->version;
        }
        auto meta = read_core_metadata(file);
        if (meta.has_value()) {
            if (!meta->name.empty()) dist_name = meta->name;
            if (!meta->version.empty()) dist_ver = yv::Version::try_parse(meta->version);
        }
        yv::Version ver = dist_ver.value_or(yv::Version::parse("0.0.0"));
        auto inst = yv::dist::InstalledDist::egg_info_file(dist_name, ver, file);
        out.index_distribution(inst, std::move(meta));
    }

    // 4. Файлы .egg-link (legacy editable)
    for (const auto& file : file_entries) {
        const std::string name = file.filename().string();
        if (!name.ends_with(".egg-link")) continue;
        auto content = read_text_file(file);
        if (!content.has_value()) continue;
        std::istringstream iss(*content);
        std::string project_dir_str;
        std::getline(iss, project_dir_str);
        project_dir_str = trim_whitespace(project_dir_str);
        if (project_dir_str.empty()) continue;

        fs::path project_dir(project_dir_str);
        std::string pkg = name.substr(0, name.size() - 9);
        std::optional<yv::Version> ver;

        if (fs::exists(project_dir, ec) && fs::is_directory(project_dir, ec)) {
            for (const auto& e : fs::directory_iterator(project_dir, ec)) {
                if (e.path().filename().string().find(".egg-info") != std::string::npos) {
                    auto meta = read_core_metadata(fs::is_directory(e.path(), ec)
                                                       ? e.path() / "PKG-INFO"
                                                       : e.path());
                    if (meta.has_value()) {
                        if (!meta->name.empty()) pkg = meta->name;
                        ver = yv::Version::try_parse(meta->version);
                    }
                    break;
                }
            }
        }
        auto inst = yv::dist::InstalledDist::legacy_editable(
            pkg, ver.value_or(yv::Version::parse("0.0.0")), file);
        out.index_distribution(inst, std::nullopt);
    }

    // 5. Файлы .pth (PEP 660 / setuptools __editable__*.pth)
    for (const auto& file : file_entries) {
        const std::string name = file.filename().string();
        if (!name.ends_with(".pth")) continue;
        const std::string stem = name.substr(0, name.size() - 4);
        // Ищем только файлы, похожие на автосгенерированные editable (__editable__.*)
        if (stem.rfind("__editable__", 0) != 0) continue;

        // Уже зарегистрирован через direct_url.json?
        std::string pkg = stem;
        auto dot = pkg.find('.');
        if (dot != std::string::npos) pkg = pkg.substr(0, dot);
        std::string key = normalize_key(pkg);
        bool already = false;
        for (const auto& idx : out.by_name_[key]) {
            if (const auto& ent = out.entries_[idx]; ent.has_value() && ent->dist.is_editable()) {
                already = true;
                break;
            }
        }
        if (already) continue;

        auto inst = yv::dist::InstalledDist::legacy_editable(
            pkg, yv::Version::parse("0.0.0"), file);
        out.index_distribution(inst, std::nullopt);
    }
}

std::optional<yv::pypi::CoreMetadata> SitePackages::read_core_metadata(const fs::path& path) {
    auto content = read_text_file(path);
    if (!content.has_value()) return std::nullopt;
    try {
        return yv::pypi::CoreMetadata::parse(*content);
    } catch (...) {
        return std::nullopt;
    }
}

std::size_t SitePackages::index_distribution(yv::dist::InstalledDist dist,
                                             std::optional<yv::pypi::CoreMetadata> metadata) {
    std::size_t idx = entries_.size();
    Entry e;
    e.dist = dist;
    e.metadata = std::move(metadata);
    distributions_.push_back(e.dist);
    entries_.push_back(std::move(e));
    return idx;
}

void SitePackages::rebuild_name_index() {
    distributions_.clear();
    by_name_.clear();
    distributions_.reserve(entries_.size());
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (!entries_[i].has_value() || entries_[i]->removed) continue;
        const auto& dist = entries_[i]->dist;
        std::size_t new_idx = distributions_.size();
        distributions_.push_back(dist);
        std::string key = normalize_key(dist.name());
        by_name_[key].push_back(new_idx);
    }
}

// ============================================================================
// SitePackages: предоставление установленных пакетов
// ============================================================================

std::vector<yv::dist::InstalledDist> SitePackages::iter() const {
    return distributions_;
}

std::vector<yv::dist::InstalledDist> SitePackages::get_packages(
    const yv::PackageName& name) const {
    return get_packages(std::string_view(name.as_str()));
}

std::vector<yv::dist::InstalledDist> SitePackages::get_packages(std::string_view name) const {
    std::vector<yv::dist::InstalledDist> out;
    if (name.empty()) return out;
    std::string key = normalize_key(name);
    auto it = by_name_.find(key);
    if (it == by_name_.end()) return out;
    for (std::size_t idx : it->second) {
        if (idx < entries_.size() && entries_[idx].has_value() && !entries_[idx]->removed) {
            out.push_back(entries_[idx]->dist);
        }
    }
    return out;
}

bool SitePackages::is_empty() const {
    return distributions_.empty();
}

std::vector<yv::dist::InstalledDist> SitePackages::get_urls(const yv::DisplaySafeUrl& url) const {
    return get_urls(std::string_view(url.as_str()));
}

std::vector<yv::dist::InstalledDist> SitePackages::get_urls(std::string_view url) const {
    std::vector<yv::dist::InstalledDist> out;
    auto it = by_url_.find(std::string(url));
    if (it == by_url_.end()) return out;
    for (std::size_t idx : it->second) {
        if (idx < entries_.size() && entries_[idx].has_value() && !entries_[idx]->removed) {
            out.push_back(entries_[idx]->dist);
        }
    }
    return out;
}

// ============================================================================
// Обратная совместимость: add/remove/has/get_version/all_packages
// ============================================================================

bool SitePackages::has_package(const std::string& name) const {
    std::string key = normalize_key(name);
    auto it = by_name_.find(key);
    if (it != by_name_.end() && !it->second.empty()) return true;
    // Дополнительно проверить точное совпадение имени
    for (const auto& dist : distributions_) {
        if (dist.name() == name) return true;
    }
    return false;
}

std::optional<std::string> SitePackages::get_version(const std::string& name) const {
    std::string key = normalize_key(name);
    auto it = by_name_.find(key);
    if (it != by_name_.end()) {
        for (std::size_t idx : it->second) {
            if (idx < entries_.size() && entries_[idx].has_value() && !entries_[idx]->removed) {
                return entries_[idx]->dist.version().to_string();
            }
        }
    }
    return std::nullopt;
}

void SitePackages::add_package(const std::string& name,
                               const std::string& version,
                               const std::string& dist_info_path) {
    yv::Version ver = yv::Version::try_parse(version).value_or(yv::Version::parse("0.0.0"));
    fs::path p = dist_info_path.empty() ? (site_packages_dir_ / (name + "-" + version + ".dist-info"))
                                        : fs::path(dist_info_path);
    auto inst = yv::dist::InstalledDist::registry(name, ver, p);
    index_distribution(inst, std::nullopt);
    rebuild_name_index();
}

void SitePackages::remove_package(const std::string& name) {
    std::string key = normalize_key(name);
    std::string removed_name;
    for (auto& ent : entries_) {
        if (!ent.has_value() || ent->removed) continue;
        if (normalize_key(ent->dist.name()) == key || ent->dist.name() == name) {
            ent->removed = true;
            removed_name = ent->dist.name();
        }
    }
    if (!removed_name.empty()) {
        by_url_.clear();
    }
    rebuild_name_index();
}

std::vector<std::string> SitePackages::all_packages() const {
    std::vector<std::string> names;
    names.reserve(distributions_.size());
    for (const auto& dist : distributions_) {
        names.push_back(dist.name());
    }
    return names;
}

// ============================================================================
// satisfies: проверка удовлетворённости требований и ограничений
// ============================================================================

SatisfiesResult SitePackages::satisfies(const std::vector<std::string>& requirements,
                                        const std::vector<std::string>& constraints,
                                        const yv::MarkerEnvironment* markers) const {
    std::vector<yv::Requirement> parsed_reqs;
    parsed_reqs.reserve(requirements.size());
    for (const auto& raw : requirements) {
        try {
            parsed_reqs.push_back(yv::Requirement::parse(raw));
        } catch (const std::exception& e) {
            return SatisfiesResult::unsatisfied("Invalid requirement `" + raw + "`: " + e.what());
        }
    }
    std::vector<yv::Requirement> parsed_cons;
    parsed_cons.reserve(constraints.size());
    for (const auto& raw : constraints) {
        try {
            parsed_cons.push_back(yv::Requirement::parse(raw));
        } catch (const std::exception& e) {
            return SatisfiesResult::unsatisfied("Invalid constraint `" + raw + "`: " + e.what());
        }
    }
    return satisfies_parsed(parsed_reqs, parsed_cons, markers);
}

SatisfiesResult SitePackages::satisfies_parsed(const std::vector<yv::Requirement>& requirements,
                                               const std::vector<yv::Requirement>& constraints,
                                               const yv::MarkerEnvironment* markers) const {
    SatisfiesResult result = SatisfiesResult::fresh();
    const yv::MarkerEnvironment env = markers ? *markers : yv::MarkerEnvironment::current();

    for (const auto& req : requirements) {
        // Пропускаем требования, чьи маркеры не выполняются для текущего окружения.
        if (!req.evaluate_markers(env, {})) continue;

        auto installed = get_packages(std::string_view(req.name));
        if (installed.empty()) {
            result.kind = SatisfiesResult::Kind::Unsatisfied;
            result.satisfied = false;
            result.missing.push_back(req.name);
            continue;
        }
        bool any_match = false;
        for (const auto& dist : installed) {
            if (dist.satisfies(req)) {
                any_match = true;
                break;
            }
        }
        if (!any_match) {
            result.kind = SatisfiesResult::Kind::Unsatisfied;
            result.satisfied = false;
            result.conflicts.push_back(
                req.name + " (installed: " + installed.front().version().to_string() + ")");
        }
    }

    for (const auto& con : constraints) {
        if (!con.evaluate_markers(env, {})) continue;
        auto installed = get_packages(std::string_view(con.name));
        if (installed.empty()) continue;
        for (const auto& dist : installed) {
            if (!dist.satisfies(con)) {
                result.kind = SatisfiesResult::Kind::Unsatisfied;
                result.satisfied = false;
                result.conflicts.push_back(
                    con.name + " violates constraint (installed: " +
                    dist.version().to_string() + ")");
                break;
            }
        }
    }

    if (result.is_unsatisfied() && result.reason.empty()) {
        std::vector<std::string> parts;
        for (const auto& m : result.missing) parts.push_back("missing " + m);
        for (const auto& c : result.conflicts) parts.push_back(c);
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (i > 0) result.reason += "; ";
            result.reason += parts[i];
        }
    }
    return result;
}

// ============================================================================
// diagnostics: полная проверка согласованности окружения (pip check / uv pip check)
// ============================================================================

std::vector<SitePackagesDiagnostic> SitePackages::diagnostics(
    const yv::MarkerEnvironment& env) const {
    std::vector<SitePackagesDiagnostic> out;

    // Сортируем имена пакетов для детерминированного порядка диагностик.
    std::vector<std::string> sorted_names;
    sorted_names.reserve(by_name_.size());
    for (const auto& [name, _] : by_name_) {
        sorted_names.push_back(name);
    }
    std::sort(sorted_names.begin(), sorted_names.end());

    for (const auto& key : sorted_names) {
        auto it = by_name_.find(key);
        if (it == by_name_.end() || it->second.empty()) continue;

        std::vector<std::size_t> active;
        active.reserve(it->second.size());
        for (std::size_t idx : it->second) {
            if (idx < entries_.size() && entries_[idx].has_value() && !entries_[idx]->removed) {
                active.push_back(idx);
            }
        }
        if (active.empty()) continue;

        // 1. Обнаружение дублирующихся установленных дистрибутивов
        if (active.size() > 1) {
            SitePackagesDiagnostic diag;
            diag.kind = SitePackagesDiagnostic::Kind::DuplicatePackage;
            diag.package = entries_[active.front()]->dist.name();
            diag.version = entries_[active.front()]->dist.version().to_string();
            for (std::size_t idx : active) {
                diag.paths.push_back(entries_[idx]->dist.path().string());
            }
            diag.detail = diag.to_string();
            out.push_back(std::move(diag));
            continue;
        }

        const Entry& entry = *entries_[active.front()];
        const auto& dist = entry.dist;

        // 2. Чтение метаданных дистрибутива
        std::optional<yv::pypi::CoreMetadata> meta = entry.metadata;
        if (!meta.has_value()) {
            meta = dist.read_metadata();
        }
        if (!meta.has_value()) {
            // У legacy editable нет METADATA — не считаем это ошибкой согласованности.
            if (!dist.is_legacy_editable()) {
                SitePackagesDiagnostic diag;
                diag.kind = SitePackagesDiagnostic::Kind::MetadataUnavailable;
                diag.package = dist.name();
                diag.version = dist.version().to_string();
                diag.paths.push_back(dist.path().string());
                diag.detail = diag.to_string();
                out.push_back(std::move(diag));
            }
            continue;
        }

        // 3. Проверка Requires-Python (нижние границы, верхние игнорируются как в uv)
        if (!meta->requires_python.empty() &&
            requires_python_incompatible(meta->requires_python, env.python_full_version)) {
            SitePackagesDiagnostic diag;
            diag.kind = SitePackagesDiagnostic::Kind::IncompatiblePythonVersion;
            diag.package = dist.name();
            diag.version = dist.version().to_string();
            diag.requires_python = meta->requires_python;
            diag.detail = env.python_full_version.to_string();
            out.push_back(std::move(diag));
        }

        // 4. Проверка зависимостей requires_dist
        for (const auto& req_str : meta->requires_dist) {
            std::optional<yv::Requirement> req;
            try {
                req = yv::Requirement::parse(req_str);
            } catch (...) {
                continue;
            }
            if (!req.has_value()) continue;
            if (!req->evaluate_markers(env, {})) continue;

            auto installed = get_packages(std::string_view(req->name));
            if (installed.empty()) {
                SitePackagesDiagnostic diag;
                diag.kind = SitePackagesDiagnostic::Kind::MissingDependency;
                diag.package = dist.name();
                diag.version = dist.version().to_string();
                diag.requirement = req_str;
                diag.detail = diag.to_string();
                out.push_back(std::move(diag));
            } else if (installed.size() == 1) {
                if (!installed.front().satisfies(*req)) {
                    SitePackagesDiagnostic diag;
                    diag.kind = SitePackagesDiagnostic::Kind::IncompatibleDependency;
                    diag.package = dist.name();
                    diag.version = dist.version().to_string();
                    diag.requirement = req_str;
                    diag.installed_version = installed.front().version().to_string();
                    diag.detail = diag.to_string();
                    out.push_back(std::move(diag));
                }
            }
        }
    }

    return out;
}

} // namespace yv::installer
