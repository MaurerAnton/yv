// yv-build-backend: валидация PEP 621 / PEP 639 и сериализация Core Metadata 2.4, entry_points.txt, WHEEL, RECORD

#include "yv/build_backend/metadata.hpp"

#include <algorithm>
#include <cstddef>
#include <sstream>
#include <tuple>

namespace yv::build_backend {

namespace {

std::string join_strings(const std::vector<std::string>& items, std::string_view sep) {
    std::string out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) out.append(sep);
        out.append(items[i]);
    }
    return out;
}

void validate_requirement_line(const std::string& dep) {
    if (dep.empty()) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidRequirement,
                                "Dependency string must not be empty");
    }
    // Проверяем базовое имя зависимости (PEP 508): токен до оператора версии / extras / marker
    std::size_t end = 0;
    while (end < dep.size()) {
        char c = dep[end];
        if (c == ' ' || c == '\t' || c == '[' || c == ';' || c == '<' || c == '>' ||
            c == '=' || c == '!' || c == '~' || c == '@' || c == '(') {
            break;
        }
        ++end;
    }
    std::string_view name_part(dep.data(), end);
    if (!yv::PackageName::is_valid(name_part)) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidRequirement,
                                "Invalid requirement `" + dep + "`");
    }
}

} // namespace

// ============================================================================
// Валидация
// ============================================================================

void PyProjectMetadata::validate() const {
    if (name.empty()) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidMetadata,
                                "Package name must not be empty");
    }

    static const std::vector<std::string> valid_dynamic = {
        "version", "description", "readme", "requires-python", "license", "license-files",
        "authors", "maintainers", "keywords", "classifiers", "urls", "scripts",
        "gui-scripts", "entry-points", "dependencies", "optional-dependencies",
    };
    for (const auto& f : dynamic) {
        if (f == "name") {
            throw BuildBackendError(BuildBackendError::Kind::InvalidMetadata,
                                    "`project.name` cannot be listed in `project.dynamic`");
        }
        if (std::find(valid_dynamic.begin(), valid_dynamic.end(), f) == valid_dynamic.end()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidMetadata,
                                    "Unknown dynamic field `" + f + "` in `project.dynamic`");
        }
    }

    // PEP 639: SPDX-выражение несовместимо с legacy-полем text/file
    if (license.spdx_expression && (license.text || license.file)) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidMetadata,
                                "`project.license` cannot combine SPDX expression with legacy text/file");
    }
    if (license.spdx_expression && license.spdx_expression->empty()) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidMetadata,
                                "`project.license` SPDX expression must not be empty");
    }

    for (const auto& dep : dependencies) {
        validate_requirement_line(dep);
    }
    for (const auto& [extra, deps] : optional_dependencies) {
        if (!yv::PackageName::is_valid(extra)) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidMetadata,
                                    "Invalid extra name `" + extra + "`");
        }
        for (const auto& d : deps) {
            validate_requirement_line(d);
        }
    }
}

// ============================================================================
// Сериализация Core Metadata 2.4
// ============================================================================

std::string PyProjectMetadata::dist_info_dir_name() const {
    return name.as_dist_info_name() + "-" + version.to_string() + ".dist-info";
}

std::string PyProjectMetadata::to_core_metadata_string() const {
    validate();

    std::ostringstream out;
    out << "Metadata-Version: " << metadata_version << "\n";
    out << "Name: " << name.as_str() << "\n";
    out << "Version: " << version.to_string() << "\n";

    if (summary && !summary->empty()) {
        out << "Summary: " << *summary << "\n";
    }
    if (requires_python && !requires_python->empty()) {
        out << "Requires-Python: " << *requires_python << "\n";
    }

    if (license.spdx_expression && !license.spdx_expression->empty()) {
        out << "License-Expression: " << *license.spdx_expression << "\n";
    } else if (license.text && !license.text->empty()) {
        out << "License: " << *license.text << "\n";
    }

    for (const auto& lf : license_files) {
        out << "License-File: " << lf.generic_string() << "\n";
    }

    if (!keywords.empty()) {
        out << "Keywords: " << join_strings(keywords, ",") << "\n";
    }

    if (!authors.empty()) {
        std::vector<std::string> formatted;
        for (const auto& a : authors) {
            auto s = a.to_rfc822();
            if (!s.empty()) formatted.push_back(std::move(s));
        }
        if (!formatted.empty()) {
            out << "Author: " << join_strings(formatted, ", ") << "\n";
        }
    }

    for (const auto& c : classifiers) {
        out << "Classifier: " << c << "\n";
    }
    for (const auto& [label, url] : urls) {
        out << "Project-URL: " << label << ", " << url << "\n";
    }

    if (readme && !readme->content_type.empty() &&
        readme->description_content_type_header() != "text/plain") {
        out << "Description-Content-Type: " << readme->description_content_type_header() << "\n";
    }

    for (const auto& dep : dependencies) {
        out << "Requires-Dist: " << dep << "\n";
    }
    for (const auto& [extra, deps] : optional_dependencies) {
        out << "Provides-Extra: " << extra << "\n";
        std::string norm_extra = yv::PackageName::normalize(extra);
        for (const auto& dep : deps) {
            out << "Requires-Dist: " << dep << "; extra == \"" << norm_extra << "\"\n";
        }
    }

    out << "\n";
    if (readme && !readme->description.empty()) {
        out << readme->description;
        if (readme->description.back() != '\n') {
            out << "\n";
        }
    }
    return out.str();
}

// ============================================================================
// entry_points.txt / WHEEL / RECORD
// ============================================================================

std::string PyProjectMetadata::to_entry_points_txt() const {
    std::ostringstream out;
    bool first = true;

    auto write_group = [&](std::string_view group,
                           const std::map<std::string, std::string>& entries) {
        if (entries.empty()) return;
        if (!first) out << "\n";
        first = false;
        out << "[" << group << "]\n";
        for (const auto& [k, v] : entries) {
            out << k << " = " << v << "\n";
        }
    };

    write_group("console_scripts", scripts);
    write_group("gui_scripts", gui_scripts);
    for (const auto& [grp, entries] : entry_points) {
        write_group(grp, entries);
    }
    return out.str();
}

std::string PyProjectMetadata::to_wheel_file_string(std::string_view tag,
                                                    std::string_view generator) const {
    std::ostringstream out;
    out << "Wheel-Version: 1.0\n";
    out << "Generator: " << generator << "\n";
    out << "Root-Is-Purelib: true\n";
    out << "Tag: " << tag << "\n";
    return out.str();
}

std::string format_record_csv(
    const std::vector<std::tuple<std::string, std::string, std::uint64_t>>& records) {
    std::ostringstream out;
    for (const auto& [path, sha256_b64, size] : records) {
        out << path << ",sha256=" << sha256_b64 << "," << size << "\n";
    }
    return out.str();
}

} // namespace yv::build_backend
