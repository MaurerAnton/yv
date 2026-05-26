#include "yv/requirements.hpp"
#include <algorithm>
#include <regex>
#include <sstream>

namespace yv::requirements {

std::optional<RequirementsEntry> RequirementsEntry::parse(std::string_view line) {
    std::string l(line);
    // Strip comments and whitespace
    auto comment = l.find('#');
    if (comment != std::string::npos) l = l.substr(0, comment);
    while (!l.empty() && (l.front() == ' ' || l.front() == '\t')) l.erase(0, 1);
    while (!l.empty() && (l.back() == ' ' || l.back() == '\t')) l.pop_back();
    if (l.empty()) return std::nullopt;

    RequirementsEntry e;
    e.raw = l;

    // Check for editable (-e)
    if (l.starts_with("-e ") || l.starts_with("--editable ")) {
        e.editable = true;
        l = l.substr(l.find(' ') + 1);
        while (!l.empty() && l.front() == ' ') l.erase(0, 1);
    }

    // Check for URL or path
    if (l.starts_with("http://") || l.starts_with("https://") || l.starts_with("git+")) {
        e.url = l;
        // Extract name from URL
        auto last_slash = l.rfind('/');
        if (last_slash != std::string::npos) {
            auto fname = l.substr(last_slash + 1);
            auto dash = fname.find('-');
            if (dash != std::string::npos) e.name = fname.substr(0, dash);
        }
        return e;
    }

    // Parse package name and version
    auto op = l.find_first_of(">=<~!;[");
    if (op != std::string::npos) {
        e.name = l.substr(0, op);
        while (!e.name.empty() && e.name.back() == ' ') e.name.pop_back();
        auto rest = l.substr(op);
        // Separate version spec and markers
        auto semi = rest.find(';');
        if (semi != std::string::npos) {
            e.version_spec = rest.substr(0, semi);
            e.marker = rest.substr(semi + 1);
        } else {
            e.version_spec = rest;
        }
    } else {
        e.name = l;
    }

    // Normalize name
    e.name = PackageName::normalize(e.name);

    // Extract extras from name (e.g., "requests[security]")
    auto bracket = e.name.find('[');
    if (bracket != std::string::npos) {
        auto close = e.name.find(']', bracket);
        if (close != std::string::npos) {
            auto extras_str = e.name.substr(bracket + 1, close - bracket - 1);
            std::istringstream iss(extras_str);
            std::string extra;
            while (std::getline(iss, extra, ',')) {
                while (!extra.empty() && extra.front() == ' ') extra.erase(0, 1);
                while (!extra.empty() && extra.back() == ' ') extra.pop_back();
                if (!extra.empty()) e.extras.push_back(extra);
            }
            e.name = e.name.substr(0, bracket);
        }
    }

    return e;
}

RequirementsSpecification RequirementsSpecification::from_file(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) return RequirementsSpecification{};
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return from_requirements_txt(content);
}

RequirementsSpecification RequirementsSpecification::from_requirements_txt(const std::string& content) {
    RequirementsSpecification spec;
    std::istringstream iss(content);
    std::string line;
    bool in_constraints = false;
    bool in_overrides = false;

    while (std::getline(iss, line)) {
        if (line.starts_with("-c ") || line.starts_with("--constraint ")) {
            in_constraints = true; continue;
        }
        if (line.starts_with("--override")) { in_overrides = true; continue; }

        auto entry = RequirementsEntry::parse(line);
        if (!entry) continue;

        if (in_overrides) spec.overrides.push_back(*entry);
        else if (in_constraints) spec.constraints.push_back(*entry);
        else spec.requirements.push_back(*entry);
    }
    return spec;
}

RequirementsSpecification RequirementsSpecification::from_toml(const std::string& content) {
    // Parse TOML [project] dependencies section
    RequirementsSpecification spec;
    // Extract dependencies list
    auto dep_pos = content.find("dependencies");
    if (dep_pos != std::string::npos) {
        auto bracket = content.find('[', dep_pos);
        auto close = content.find(']', bracket);
        if (bracket != std::string::npos && close != std::string::npos) {
            auto deps = content.substr(bracket + 1, close - bracket - 1);
            std::istringstream iss(deps);
            std::string dep;
            while (std::getline(iss, dep, ',')) {
                while (!dep.empty() && (dep.front() == '"' || dep.front() == '\'' || dep.front() == ' '))
                    dep.erase(0, 1);
                while (!dep.empty() && (dep.back() == '"' || dep.back() == '\'' || dep.back() == ' '))
                    dep.pop_back();
                if (!dep.empty()) {
                    auto entry = RequirementsEntry::parse(dep);
                    if (entry) spec.requirements.push_back(*entry);
                }
            }
        }
    }
    return spec;
}

} // namespace yv::requirements
