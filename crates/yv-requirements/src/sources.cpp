// Реализация RequirementsSource (sources.rs), парсинга строк и обратной совместимости
// старого API yv::requirements.

#include "yv/requirements.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <regex>
#include <sstream>

namespace yv::requirements {

namespace {

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

// Проверить, содержит ли файл блок PEP 723 (`# /// script`).
bool file_has_pep723_block(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in.is_open()) {
        return false;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (line.starts_with("# /// script") || line == "# ///") {
            return true;
        }
        // Блок должен идти в самом начале файла (после shebang).
        auto trimmed = line;
        while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) {
            trimmed.erase(0, 1);
        }
        if (!trimmed.empty() && !trimmed.starts_with("#!") && !trimmed.starts_with("#")) {
            return false;
        }
    }
    return false;
}

// Конвертировать RequirementsTxtRequirement в RequirementsEntry (старый формат).
RequirementsEntry to_legacy_entry(const requirements_txt::RequirementEntry& src) {
    RequirementsEntry e;
    e.raw = src.raw_requirement();
    e.hashes = src.hashes;
    e.editable = src.editable || src.requirement.is_editable();

    if (src.requirement.is_named()) {
        const auto& req = src.requirement.requirement();
        e.name = req.name;
        e.extras = req.extras;
        if (req.version_spec.has_value()) {
            e.version_spec = req.version_spec->to_string();
        }
        if (!req.marker.is_always_true()) {
            if (auto ms = req.marker.try_to_string()) {
                if (*ms != "always") {
                    e.marker = *ms;
                }
            }
        }
    } else {
        e.name = src.requirement.name();
    }

    if (auto url = src.requirement.direct_url()) {
        std::string u = url->as_str();
        if (requirements_txt::is_vcs_url(u) || u.starts_with("http://") ||
            u.starts_with("https://") || u.starts_with("file://")) {
            e.url = u;
        } else {
            e.path = u;
        }
    }
    return e;
}

} // namespace

// ============================================================
// Разбор одной строки и файла (паритет с vv-requirements)
// ============================================================

std::optional<requirements_txt::RequirementsTxtRequirement> parse_requirement_line(
    std::string_view line,
    const std::filesystem::path& working_dir,
    bool editable) {
    std::string l(line);
    while (!l.empty() && std::isspace(static_cast<unsigned char>(l.front()))) {
        l.erase(0, 1);
    }
    while (!l.empty() && std::isspace(static_cast<unsigned char>(l.back()))) {
        l.pop_back();
    }
    if (l.empty() || l.starts_with('#')) {
        return std::nullopt;
    }

    // Удаляем inline-комментарий вне кавычек.
    bool in_single = false;
    bool in_double = false;
    for (std::size_t i = 0; i < l.size(); ++i) {
        if (l[i] == '\'' && !in_double) {
            in_single = !in_single;
        } else if (l[i] == '"' && !in_single) {
            in_double = !in_double;
        } else if (l[i] == '#' && !in_single && !in_double &&
                   (i == 0 || std::isspace(static_cast<unsigned char>(l[i - 1])))) {
            l = l.substr(0, i);
            break;
        }
    }
    while (!l.empty() && std::isspace(static_cast<unsigned char>(l.back()))) {
        l.pop_back();
    }
    if (l.empty()) {
        return std::nullopt;
    }

    if (l.starts_with("-e ") || l.starts_with("--editable ") ||
        l.starts_with("-e=") || l.starts_with("--editable=")) {
        editable = true;
        auto sep = l.find_first_of(" =");
        l = l.substr(sep + 1);
        while (!l.empty() && std::isspace(static_cast<unsigned char>(l.front()))) {
            l.erase(0, 1);
        }
    }

    try {
        return requirements_txt::RequirementsTxtRequirement::parse(l, working_dir, editable);
    } catch (const std::exception&) {
        return requirements_txt::RequirementsTxtRequirement::named(
            yv::Requirement{to_lower_ascii(l), {}, std::nullopt, yv::MarkerTree::always_true()});
    }
}

std::vector<requirements_txt::RequirementEntry> parse_requirements_file(
    std::string_view content,
    const std::filesystem::path& working_dir) {
    try {
        auto parsed = requirements_txt::RequirementsTxt::parse_str(content, working_dir);
        return parsed.all_entries();
    } catch (...) {
        return {};
    }
}

// ============================================================
// Обратная совместимость: RequirementsEntry / RequirementsSpecification
// ============================================================

std::optional<RequirementsEntry> RequirementsEntry::parse(std::string_view line) {
    auto parsed = parse_requirement_line(line);
    if (!parsed) {
        return std::nullopt;
    }
    RequirementsEntry e;
    e.raw = parsed->raw_string();

    if (parsed->is_named()) {
        const auto& req = parsed->requirement();
        e.name = req.name;
        e.extras = req.extras;
        if (req.version_spec.has_value()) {
            e.version_spec = req.version_spec->to_string();
        }
        if (!req.marker.is_always_true()) {
            if (auto ms = req.marker.try_to_string()) {
                if (*ms != "always") {
                    e.marker = *ms;
                }
            }
        }
    } else {
        e.editable = parsed->is_editable();
        e.name = parsed->name();
    }

    if (auto url = parsed->direct_url()) {
        std::string u = url->as_str();
        if (requirements_txt::is_vcs_url(u) || u.starts_with("http://") ||
            u.starts_with("https://") || u.starts_with("file://")) {
            e.url = u;
        } else {
            e.path = u;
            if (parsed->is_editable()) {
                e.editable = true;
            }
        }
    }

    // Обработка `-e <path>` с установкой editable
    if (e.raw.starts_with("-e ") || e.raw.starts_with("--editable ")) {
        e.editable = true;
    }
    return e;
}

RequirementsSpecification RequirementsSpecification::from_file(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in.is_open()) {
        return RequirementsSpecification{};
    }
    std::string content((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
    return from_requirements_txt(content);
}

RequirementsSpecification RequirementsSpecification::from_requirements_txt(
    const std::string& content) {
    RequirementsSpecification spec;
    std::istringstream iss(content);
    std::string line;
    bool in_constraints = false;
    bool in_overrides = false;

    while (std::getline(iss, line)) {
        if (line.starts_with("-c ") || line.starts_with("--constraint ")) {
            in_constraints = true;
            continue;
        }
        if (line.starts_with("--override")) {
            in_overrides = true;
            continue;
        }
        auto entry = RequirementsEntry::parse(line);
        if (!entry) {
            continue;
        }
        if (in_overrides) {
            spec.overrides.push_back(*entry);
        } else if (in_constraints) {
            spec.constraints.push_back(*entry);
        } else {
            spec.requirements.push_back(*entry);
        }
    }
    return spec;
}

RequirementsSpecification RequirementsSpecification::from_toml(const std::string& content) {
    RequirementsSpecification spec;
    auto dep_pos = content.find("dependencies");
    if (dep_pos != std::string::npos) {
        auto bracket = content.find('[', dep_pos);
        auto close = content.find(']', bracket);
        if (bracket != std::string::npos && close != std::string::npos) {
            auto deps = content.substr(bracket + 1, close - bracket - 1);
            std::istringstream iss(deps);
            std::string dep;
            while (std::getline(iss, dep, ',')) {
                while (!dep.empty() &&
                       (dep.front() == '"' || dep.front() == '\'' || dep.front() == ' ' ||
                        dep.front() == '\n' || dep.front() == '\t')) {
                    dep.erase(0, 1);
                }
                while (!dep.empty() &&
                       (dep.back() == '"' || dep.back() == '\'' || dep.back() == ' ' ||
                        dep.back() == '\n' || dep.back() == '\t')) {
                    dep.pop_back();
                }
                if (!dep.empty()) {
                    auto entry = RequirementsEntry::parse(dep);
                    if (entry) {
                        spec.requirements.push_back(*entry);
                    }
                }
            }
        }
    }
    return spec;
}

// ============================================================
// RequirementsSource
// ============================================================

RequirementsSource RequirementsSource::package(
    requirements_txt::RequirementsTxtRequirement req) {
    RequirementsSource s;
    s.kind_ = Kind::Package;
    s.requirement_ = std::move(req);
    return s;
}

RequirementsSource RequirementsSource::editable(
    requirements_txt::RequirementsTxtRequirement req) {
    RequirementsSource s;
    s.kind_ = Kind::Editable;
    s.requirement_ = std::move(req);
    return s;
}

RequirementsSource RequirementsSource::editable_path(std::filesystem::path path) {
    RequirementsSource s;
    s.kind_ = Kind::EditablePath;
    s.path_ = std::move(path);
    return s;
}

RequirementsSource RequirementsSource::pep723_script(std::filesystem::path path) {
    RequirementsSource s;
    s.kind_ = Kind::Pep723Script;
    s.path_ = std::move(path);
    return s;
}

RequirementsSource RequirementsSource::pep723_metadata(yv::scripts::Pep723Metadata metadata) {
    RequirementsSource s;
    s.kind_ = Kind::Pep723Metadata;
    s.pep723_metadata_ = std::move(metadata);
    return s;
}

RequirementsSource RequirementsSource::requirements_txt(std::filesystem::path path) {
    RequirementsSource s;
    s.kind_ = Kind::RequirementsTxt;
    s.path_ = std::move(path);
    return s;
}

RequirementsSource RequirementsSource::pyproject(std::filesystem::path path) {
    RequirementsSource s;
    s.kind_ = Kind::Pyproject;
    s.path_ = std::move(path);
    return s;
}

RequirementsSource RequirementsSource::setup_py(std::filesystem::path path) {
    RequirementsSource s;
    s.kind_ = Kind::SetupPy;
    s.path_ = std::move(path);
    return s;
}

RequirementsSource RequirementsSource::setup_cfg(std::filesystem::path path) {
    RequirementsSource s;
    s.kind_ = Kind::SetupCfg;
    s.path_ = std::move(path);
    return s;
}

RequirementsSource RequirementsSource::setup_py_and_cfg(std::filesystem::path path) {
    RequirementsSource s;
    s.kind_ = Kind::SetupPyAndCfg;
    s.path_ = std::move(path);
    return s;
}

RequirementsSource RequirementsSource::group(std::filesystem::path pyproject_path,
                                             std::string group_name) {
    RequirementsSource s;
    s.kind_ = Kind::Group;
    s.path_ = std::move(pyproject_path);
    s.group_name_ = std::move(group_name);
    return s;
}

RequirementsSource RequirementsSource::extensionless(std::filesystem::path path) {
    RequirementsSource s;
    s.kind_ = Kind::Extensionless;
    s.path_ = std::move(path);
    return s;
}

RequirementsSource RequirementsSource::stdin_source() {
    RequirementsSource s;
    s.kind_ = Kind::Stdin;
    return s;
}

RequirementsSource RequirementsSource::from_path(const std::filesystem::path& path) {
    auto filename = path.filename().string();
    std::string lower_name = to_lower_ascii(filename);
    auto ext = to_lower_ascii(path.extension().string());

    if (lower_name == "pyproject.toml") {
        return RequirementsSource::pyproject(path);
    }
    if (lower_name == "setup.py") {
        if (std::filesystem::exists(path.parent_path() / "setup.cfg")) {
            return RequirementsSource::setup_py_and_cfg(path);
        }
        return RequirementsSource::setup_py(path);
    }
    if (lower_name == "setup.cfg") {
        if (std::filesystem::exists(path.parent_path() / "setup.py")) {
            return RequirementsSource::setup_py_and_cfg(path);
        }
        return RequirementsSource::setup_cfg(path);
    }
    if (ext == ".py" || ext == ".pyw") {
        return RequirementsSource::pep723_script(path);
    }
    if (ext == ".txt" || ext == ".in") {
        return RequirementsSource::requirements_txt(path);
    }
    // Файл без расширения: проверяем наличие блока PEP 723.
    if (ext.empty()) {
        if (file_has_pep723_block(path)) {
            return RequirementsSource::pep723_script(path);
        }
        return RequirementsSource::extensionless(path);
    }
    return RequirementsSource::requirements_txt(path);
}

RequirementsSource RequirementsSource::from_str(std::string_view input,
                                                const std::filesystem::path& working_dir) {
    std::string trimmed(input);
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) {
        trimmed.erase(0, 1);
    }
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) {
        trimmed.pop_back();
    }

    if (trimmed == "-") {
        return RequirementsSource::stdin_source();
    }

    std::filesystem::path p(trimmed);
    if (!p.is_absolute() && !working_dir.empty()) {
        p = working_dir / p;
    }
    std::error_code ec;
    if (std::filesystem::exists(p, ec)) {
        if (std::filesystem::is_directory(p, ec)) {
            return RequirementsSource::editable_path(p);
        }
        return RequirementsSource::from_path(p);
    }

    // Не файл: разбираем как требование или editable-путь.
    if (trimmed.starts_with("-e ") || trimmed.starts_with("--editable ")) {
        auto sep = trimmed.find_first_of(" =");
        std::string target = trimmed.substr(sep + 1);
        while (!target.empty() && std::isspace(static_cast<unsigned char>(target.front()))) {
            target.erase(0, 1);
        }
        auto req = requirements_txt::RequirementsTxtRequirement::parse(target, working_dir, true);
        return RequirementsSource::editable(std::move(req));
    }

    auto req = requirements_txt::RequirementsTxtRequirement::parse(trimmed, working_dir, false);
    return RequirementsSource::package(std::move(req));
}

std::string RequirementsSource::display() const {
    switch (kind_) {
    case Kind::Package:
        return requirement_ ? requirement_->to_string() : "<package>";
    case Kind::Editable:
        return requirement_ ? ("-e " + requirement_->to_string()) : "-e <editable>";
    case Kind::EditablePath:
        return "-e " + path_.string();
    case Kind::Pep723Script:
        return path_.string();
    case Kind::Pep723Metadata:
        return "<PEP 723 metadata>";
    case Kind::RequirementsTxt:
        return path_.string();
    case Kind::Pyproject:
        return path_.string();
    case Kind::SetupPy:
        return path_.string();
    case Kind::SetupCfg:
        return path_.string();
    case Kind::SetupPyAndCfg:
        return path_.string();
    case Kind::Group:
        return path_.string() + ":" + group_name_;
    case Kind::Extensionless:
        return path_.string();
    case Kind::Stdin:
        return "-";
    }
    return {};
}

} // namespace yv::requirements
