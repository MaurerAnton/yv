// Реализация RFC 822 парсера/сериализатора Core Metadata, Metadata23, ResolutionMetadata

#include "yv/pypi_types/metadata.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <sstream>

namespace yv::pypi {

namespace {

std::string trim_ascii(std::string_view s) {
    std::size_t begin = 0;
    while (begin < s.size() && (s[begin] == ' ' || s[begin] == '\t' || s[begin] == '\r' || s[begin] == '\n')) {
        ++begin;
    }
    std::size_t end = s.size();
    while (end > begin && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return std::string(s.substr(begin, end - begin));
}

std::string to_lower_ascii(std::string_view s) {
    std::string out(s.size(), '\0');
    for (std::size_t i = 0; i < s.size(); ++i) {
        out[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
    }
    return out;
}

std::string to_title_hyphen(std::string_view s) {
    std::string out(s.size(), '\0');
    bool cap_next = true;
    for (std::size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == '-' || c == '_') {
            out[i] = '-';
            cap_next = true;
        } else {
            out[i] = static_cast<char>(cap_next ? std::toupper(c) : std::tolower(c));
            cap_next = false;
        }
    }
    return out;
}

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::string encode_words_decode(std::string_view value) {
    // Декодирование RFC 2047 закодированных слов вида `=?utf-8?q?...?=` / `=?utf-8?b?...?=`.
    std::string out;
    out.reserve(value.size());
    std::size_t i = 0;
    while (i < value.size()) {
        if (i + 2 < value.size() && value[i] == '=' && value[i + 1] == '?') {
            std::size_t q2 = value.find('?', i + 2);
            std::size_t q3 = (q2 != std::string_view::npos) ? value.find('?', q2 + 1) : std::string_view::npos;
            std::size_t end = (q3 != std::string_view::npos) ? value.find("?=", q3 + 1) : std::string_view::npos;
            if (q2 != std::string_view::npos && q3 == q2 + 2 && end != std::string_view::npos &&
                (value[q2 + 1] == 'Q' || value[q2 + 1] == 'q')) {
                std::string_view encoded = value.substr(q3 + 1, end - q3 - 1);
                for (std::size_t k = 0; k < encoded.size(); ++k) {
                    if (encoded[k] == '_') {
                        out.push_back(' ');
                    } else if (encoded[k] == '=' && k + 2 < encoded.size()) {
                        auto hex = [](char c) -> int {
                            if (c >= '0' && c <= '9') return c - '0';
                            if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
                            if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
                            return 0;
                        };
                        out.push_back(static_cast<char>((hex(encoded[k + 1]) << 4) | hex(encoded[k + 2])));
                        k += 2;
                    } else {
                        out.push_back(encoded[k]);
                    }
                }
                i = end + 2;
                continue;
            }
        }
        out.push_back(value[i]);
        ++i;
    }
    return out;
}

std::string parse_metadata_version(const std::string& raw) {
    std::string v = trim_ascii(raw);
    auto dot = v.find('.');
    if (dot == std::string::npos) {
        throw MetadataError(MetadataError::Kind::InvalidMetadataVersion,
                            "Invalid `Metadata-Version` field: " + raw, "Metadata-Version");
    }
    std::string major_s = v.substr(0, dot);
    std::string minor_s = v.substr(dot + 1);
    if (major_s.empty() || minor_s.empty() ||
        !std::all_of(major_s.begin(), major_s.end(), [](unsigned char c) { return std::isdigit(c); }) ||
        !std::all_of(minor_s.begin(), minor_s.end(), [](unsigned char c) { return std::isdigit(c); })) {
        throw MetadataError(MetadataError::Kind::InvalidMetadataVersion,
                            "Invalid `Metadata-Version` field: " + raw, "Metadata-Version");
    }
    return major_s + "." + minor_s;
}

} // namespace

// ============================================================================
// MetadataVersion
// ============================================================================

MetadataVersion MetadataVersion::parse(std::string_view s) {
    std::string trimmed = trim_ascii(s);
    auto dot = trimmed.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= trimmed.size()) {
        throw MetadataError(MetadataError::Kind::InvalidMetadataVersion,
                            "Invalid `Metadata-Version` field: " + std::string(s), "Metadata-Version");
    }
    int major = 0;
    int minor = 0;
    for (std::size_t i = 0; i < dot; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(trimmed[i]))) {
            throw MetadataError(MetadataError::Kind::InvalidMetadataVersion,
                                "Invalid `Metadata-Version` field: " + std::string(s), "Metadata-Version");
        }
        major = major * 10 + (trimmed[i] - '0');
    }
    for (std::size_t i = dot + 1; i < trimmed.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(trimmed[i]))) {
            throw MetadataError(MetadataError::Kind::InvalidMetadataVersion,
                                "Invalid `Metadata-Version` field: " + std::string(s), "Metadata-Version");
        }
        minor = minor * 10 + (trimmed[i] - '0');
    }
    if (major > 255 || minor > 255) {
        throw MetadataError(MetadataError::Kind::InvalidMetadataVersion,
                            "Invalid `Metadata-Version` field: " + std::string(s), "Metadata-Version");
    }
    return MetadataVersion{static_cast<uint8_t>(major), static_cast<uint8_t>(minor)};
}

std::string MetadataVersion::to_string() const {
    return std::to_string(major) + "." + std::to_string(minor);
}

// ============================================================================
// Классы полей PEP 643
// ============================================================================

std::string canonical_metadata_field_name(std::string_view field_name) {
    static const std::pair<std::string_view, std::string_view> kCanonical[] = {
        {"metadata-version", "Metadata-Version"},
        {"name", "Name"},
        {"version", "Version"},
        {"platform", "Platform"},
        {"supported-platform", "Supported-Platform"},
        {"summary", "Summary"},
        {"description", "Description"},
        {"description-content-type", "Description-Content-Type"},
        {"keywords", "Keywords"},
        {"home-page", "Home-Page"},
        {"download-url", "Download-URL"},
        {"author", "Author"},
        {"author-email", "Author-Email"},
        {"maintainer", "Maintainer"},
        {"maintainer-email", "Maintainer-Email"},
        {"license", "License"},
        {"license-expression", "License-Expression"},
        {"license-file", "License-File"},
        {"classifier", "Classifier"},
        {"requires-dist", "Requires-Dist"},
        {"requires-python", "Requires-Python"},
        {"requires-external", "Requires-External"},
        {"project-url", "Project-URL"},
        {"provides-extra", "Provides-Extra"},
        {"provides-dist", "Provides-Dist"},
        {"obsoletes-dist", "Obsoletes-Dist"},
        {"import-name", "Import-Name"},
        {"import-namespace", "Import-Namespace"},
        {"dynamic", "Dynamic"},
    };
    std::string lower = to_lower_ascii(field_name);
    for (const auto& [k, v] : kCanonical) {
        if (lower == k) return std::string(v);
    }
    return to_title_hyphen(field_name);
}

std::optional<FieldClass> field_class(std::string_view field_name, MetadataVersion version) {
    std::string name = to_lower_ascii(field_name);
    if (name == "metadata-version" || name == "name" || name == "version") {
        return FieldClass::Required;
    }
    if (name == "platform" || name == "supported-platform" || name == "classifier" ||
        name == "requires-dist" || name == "requires-external" || name == "project-url" ||
        name == "provides-extra" || name == "provides-dist" || name == "obsoletes-dist") {
        return FieldClass::MultipleUse;
    }
    if (name == "license" || name == "keywords") {
        return FieldClass::Deprecated;
    }
    if (name == "home-page" || name == "download-url" || name == "author" ||
        name == "author-email" || name == "maintainer" || name == "maintainer-email") {
        return (version >= MetadataVersion{2, 2}) ? FieldClass::Deprecated : FieldClass::Optional;
    }
    if (name == "summary" || name == "description" || name == "description-content-type") {
        return FieldClass::Optional;
    }
    if (name == "license-files" || name == "license-expression" ||
        name == "import-name" || name == "import-namespace") {
        return (version >= MetadataVersion{2, 4})
            ? std::optional<FieldClass>(FieldClass::Optional)
            : std::nullopt;
    }
    if (name == "dynamic") {
        return (version >= MetadataVersion{2, 2})
            ? std::optional<FieldClass>(FieldClass::Optional)
            : std::nullopt;
    }
    return std::nullopt;
}

// ============================================================================
// Keywords / ProjectUrls
// ============================================================================

std::string Keywords::as_metadata() const {
    std::string out;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i > 0) out += ",";
        out += values[i];
    }
    return out;
}

Keywords Keywords::parse(std::string_view raw) {
    Keywords kw;
    std::size_t i = 0;
    while (i < raw.size()) {
        while (i < raw.size() && (raw[i] == ',' || raw[i] == ';' || raw[i] == ' ' ||
                                  raw[i] == '\t' || raw[i] == '\r' || raw[i] == '\n')) {
            ++i;
        }
        std::size_t start = i;
        while (i < raw.size() && raw[i] != ',' && raw[i] != ';' && raw[i] != '\r' && raw[i] != '\n') {
            ++i;
        }
        std::string token = trim_ascii(raw.substr(start, i - start));
        if (!token.empty()) {
            kw.values.push_back(std::move(token));
        }
    }
    return kw;
}

std::vector<std::string> ProjectUrls::to_vec_str() const {
    std::vector<std::string> out;
    out.reserve(entries.size());
    for (const auto& [label, url] : entries) {
        out.push_back(label + ", " + url);
    }
    return out;
}

std::pair<std::string, std::string> ProjectUrls::parse_entry(std::string_view raw) {
    auto comma = raw.find(',');
    if (comma == std::string_view::npos) {
        return {trim_ascii(raw), ""};
    }
    return {trim_ascii(raw.substr(0, comma)), trim_ascii(raw.substr(comma + 1))};
}

// ============================================================================
// mail_headers
// ============================================================================

namespace mail_headers {

Message parse_message(std::string_view content) {
    Message msg;
    std::size_t pos = 0;
    // Разбиваем на строки с сохранением информации о завершении заголовков пустой строкой.
    std::vector<std::string_view> lines;
    while (pos < content.size()) {
        std::size_t nl = content.find('\n', pos);
        std::string_view line;
        std::size_t next_pos;
        if (nl == std::string_view::npos) {
            line = content.substr(pos);
            next_pos = content.size();
        } else {
            line = content.substr(pos, nl - pos);
            next_pos = nl + 1;
        }
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        lines.push_back(line);
        pos = next_pos;
    }

    std::size_t i = 0;
    while (i < lines.size()) {
        std::string_view line = lines[i];
        if (line.empty()) {
            ++i;
            break; // Конец блока заголовков; далее идёт тело.
        }
        if ((line[0] == ' ' || line[0] == '\t') && !msg.headers.empty()) {
            // Продолжение (folded) предыдущего заголовка.
            std::string continuation = trim_ascii(line);
            if (!msg.headers.back().value.empty() && !continuation.empty()) {
                msg.headers.back().value.push_back(' ');
            }
            msg.headers.back().value += continuation;
            ++i;
            continue;
        }
        auto colon = line.find(':');
        if (colon != std::string_view::npos) {
            std::string name = trim_ascii(line.substr(0, colon));
            std::string val = trim_ascii(line.substr(colon + 1));
            msg.headers.push_back(Header{std::move(name), encode_words_decode(val)});
        }
        ++i;
    }

    // Тело сообщения — всё после пустой строки.
    std::size_t body_offset = 0;
    std::size_t seen = 0;
    while (seen < i && body_offset < content.size()) {
        auto nl = content.find('\n', body_offset);
        if (nl == std::string_view::npos) {
            ++seen;
            break;
        }
        body_offset = nl + 1;
        ++seen;
    }
    if (body_offset < content.size()) {
        msg.body = std::string(content.substr(body_offset));
    }
    return msg;
}

std::optional<std::string> get_first_value(const Message& msg, std::string_view name) {
    for (const auto& h : msg.headers) {
        if (iequals(h.name, name)) {
            if (h.value == "UNKNOWN") return std::nullopt;
            return h.value;
        }
    }
    return std::nullopt;
}

std::vector<std::string> get_all_values(const Message& msg, std::string_view name) {
    std::vector<std::string> out;
    for (const auto& h : msg.headers) {
        if (iequals(h.name, name)) {
            if (h.value != "UNKNOWN") out.push_back(h.value);
        }
    }
    return out;
}

} // namespace mail_headers

// ============================================================================
// CoreMetadata
// ============================================================================

CoreMetadata CoreMetadata::parse(std::string_view input) {
    auto msg = mail_headers::parse_message(input);
    CoreMetadata meta;

    if (auto v = mail_headers::get_first_value(msg, "Metadata-Version")) meta.metadata_version = *v;
    if (auto v = mail_headers::get_first_value(msg, "Name")) meta.name = *v;
    if (auto v = mail_headers::get_first_value(msg, "Version")) meta.version = *v;
    if (auto v = mail_headers::get_first_value(msg, "Summary")) meta.summary = *v;
    if (auto v = mail_headers::get_first_value(msg, "Description")) {
        meta.description = *v;
    } else if (!msg.body.empty()) {
        meta.description = msg.body;
    }
    if (auto v = mail_headers::get_first_value(msg, "Description-Content-Type")) {
        meta.description_content_type = *v;
    }
    if (auto v = mail_headers::get_first_value(msg, "Keywords")) meta.keywords = *v;
    if (auto v = mail_headers::get_first_value(msg, "Home-Page")) meta.home_page = *v;
    if (auto v = mail_headers::get_first_value(msg, "Author")) meta.author = *v;
    if (auto v = mail_headers::get_first_value(msg, "Author-Email")) meta.author_email = *v;
    if (auto v = mail_headers::get_first_value(msg, "Maintainer")) meta.maintainer = *v;
    if (auto v = mail_headers::get_first_value(msg, "Maintainer-Email")) meta.maintainer_email = *v;
    if (auto v = mail_headers::get_first_value(msg, "License")) meta.license = *v;
    if (auto v = mail_headers::get_first_value(msg, "License-Expression")) meta.license_expression = *v;
    meta.license_files = mail_headers::get_all_values(msg, "License-File");
    meta.classifiers = mail_headers::get_all_values(msg, "Classifier");
    for (const auto& raw_url : mail_headers::get_all_values(msg, "Project-URL")) {
        meta.project_urls.push_back(ProjectUrls::parse_entry(raw_url));
    }
    if (auto v = mail_headers::get_first_value(msg, "Requires-Python")) meta.requires_python = *v;
    meta.requires_dist = mail_headers::get_all_values(msg, "Requires-Dist");
    meta.provides_extra = mail_headers::get_all_values(msg, "Provides-Extra");
    meta.dynamic = mail_headers::get_all_values(msg, "Dynamic");
    meta.provides_dist = mail_headers::get_all_values(msg, "Provides-Dist");
    meta.obsoletes_dist = mail_headers::get_all_values(msg, "Obsoletes-Dist");

    return meta;
}

std::string CoreMetadata::core_metadata_format() const {
    if (!metadata_version.empty()) {
        return parse_metadata_version(metadata_version);
    }
    return "2.3";
}

std::string CoreMetadata::to_string() const {
    std::string out;
    auto add = [&](std::string_view key, std::string_view val) {
        if (val.empty()) return;
        out += key;
        out += ": ";
        out += val;
        out += "\n";
    };
    add("Metadata-Version", metadata_version);
    add("Name", name);
    add("Version", version);
    add("Summary", summary);
    add("Description-Content-Type", description_content_type);
    add("Keywords", keywords);
    add("Home-Page", home_page);
    add("Author", author);
    add("Author-Email", author_email);
    add("Maintainer", maintainer);
    add("Maintainer-Email", maintainer_email);
    add("License", license);
    add("License-Expression", license_expression);
    for (const auto& lf : license_files) add("License-File", lf);
    for (const auto& c : classifiers) add("Classifier", c);
    for (const auto& [label, url] : project_urls) {
        add("Project-URL", label + ", " + url);
    }
    add("Requires-Python", requires_python);
    for (const auto& rd : requires_dist) add("Requires-Dist", rd);
    for (const auto& pe : provides_extra) add("Provides-Extra", pe);
    for (const auto& d : dynamic) add("Dynamic", d);
    for (const auto& pd : provides_dist) add("Provides-Dist", pd);
    for (const auto& od : obsoletes_dist) add("Obsoletes-Dist", od);
    if (!description.empty()) {
        out += "\n";
        out += description;
        if (description.back() != '\n') {
            out += "\n";
        }
    }
    return out;
}

// ============================================================================
// ResolutionMetadata
// ============================================================================

ResolutionMetadata ResolutionMetadata::from_core_metadata(const CoreMetadata& core) {
    ResolutionMetadata res;
    if (!core.name.empty()) {
        res.name = PackageName::parse(core.name);
    }
    if (!core.version.empty()) {
        res.version = Version::parse(core.version);
    }
    for (const auto& rd : core.requires_dist) {
        res.requires_dist.push_back(Requirement::parse(rd));
    }
    if (!core.requires_python.empty()) {
        res.requires_python = VersionSpecifiers::parse(core.requires_python);
    }
    for (const auto& pe : core.provides_extra) {
        res.provides_extra.push_back(ExtraName::parse(pe));
    }
    res.dynamic = std::find(core.dynamic.begin(), core.dynamic.end(), "version") != core.dynamic.end();
    return res;
}

ResolutionMetadata ResolutionMetadata::parse_metadata(std::string_view content) {
    auto msg = mail_headers::parse_message(content);
    ResolutionMetadata res;

    auto name_val = mail_headers::get_first_value(msg, "Name");
    if (!name_val) {
        throw MetadataError(MetadataError::Kind::FieldNotFound, "Metadata field Name not found", "Name");
    }
    res.name = PackageName::parse(*name_val);

    auto ver_val = mail_headers::get_first_value(msg, "Version");
    if (!ver_val) {
        throw MetadataError(MetadataError::Kind::FieldNotFound, "Metadata field Version not found", "Version");
    }
    res.version = Version::parse(*ver_val);

    for (const auto& raw : mail_headers::get_all_values(msg, "Requires-Dist")) {
        res.requires_dist.push_back(Requirement::parse(raw));
    }
    if (auto rp = mail_headers::get_first_value(msg, "Requires-Python")) {
        res.requires_python = VersionSpecifiers::parse(*rp);
    }
    for (const auto& raw : mail_headers::get_all_values(msg, "Provides-Extra")) {
        res.provides_extra.push_back(ExtraName::parse(raw));
    }
    for (const auto& raw : mail_headers::get_all_values(msg, "Dynamic")) {
        if (iequals(raw, "version")) {
            res.dynamic = true;
        }
    }
    return res;
}

nlohmann::json ResolutionMetadata::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    j["name"] = name.as_str();
    j["version"] = version.to_string();
    nlohmann::json rd = nlohmann::json::array();
    for (const auto& r : requires_dist) {
        rd.push_back(r.to_string());
    }
    j["requires-dist"] = std::move(rd);
    if (requires_python) {
        j["requires-python"] = requires_python->to_string();
    } else {
        j["requires-python"] = nullptr;
    }
    nlohmann::json pe = nlohmann::json::array();
    for (const auto& e : provides_extra) {
        pe.push_back(e.as_str());
    }
    j["provides-extra"] = std::move(pe);
    j["dynamic"] = dynamic;
    return j;
}

ResolutionMetadata ResolutionMetadata::from_json(const nlohmann::json& j) {
    ResolutionMetadata res;
    if (j.contains("name") && j["name"].is_string()) {
        res.name = PackageName::parse(j["name"].get<std::string>());
    }
    if (j.contains("version") && j["version"].is_string()) {
        res.version = Version::parse(j["version"].get<std::string>());
    }
    const auto* rd = j.contains("requires-dist") ? &j["requires-dist"]
                    : (j.contains("requires_dist") ? &j["requires_dist"] : nullptr);
    if (rd && rd->is_array()) {
        for (const auto& item : *rd) {
            if (item.is_string()) {
                res.requires_dist.push_back(Requirement::parse(item.get<std::string>()));
            }
        }
    }
    if (j.contains("requires-python") && j["requires-python"].is_string()) {
        res.requires_python = VersionSpecifiers::parse(j["requires-python"].get<std::string>());
    } else if (j.contains("requires_python") && j["requires_python"].is_string()) {
        res.requires_python = VersionSpecifiers::parse(j["requires_python"].get<std::string>());
    }
    const auto* pe = j.contains("provides-extra") ? &j["provides-extra"]
                    : (j.contains("provides_extra") ? &j["provides_extra"] : nullptr);
    if (pe && pe->is_array()) {
        for (const auto& item : *pe) {
            if (item.is_string()) {
                res.provides_extra.push_back(ExtraName::parse(item.get<std::string>()));
            }
        }
    }
    if (j.contains("dynamic") && j["dynamic"].is_boolean()) {
        res.dynamic = j["dynamic"].get<bool>();
    }
    return res;
}

// ============================================================================
// Metadata23
// ============================================================================

Metadata23 Metadata23::parse(std::string_view content) {
    auto msg = mail_headers::parse_message(content);
    Metadata23 m;

    if (auto v = mail_headers::get_first_value(msg, "Metadata-Version")) m.metadata_version = *v;
    if (auto v = mail_headers::get_first_value(msg, "Name")) m.name = *v;
    if (auto v = mail_headers::get_first_value(msg, "Version")) m.version = *v;
    m.platforms = mail_headers::get_all_values(msg, "Platform");
    m.supported_platforms = mail_headers::get_all_values(msg, "Supported-Platform");
    m.summary = mail_headers::get_first_value(msg, "Summary");
    if (auto v = mail_headers::get_first_value(msg, "Description")) {
        m.description = *v;
    } else if (!msg.body.empty()) {
        m.description = msg.body;
    }
    m.description_content_type = mail_headers::get_first_value(msg, "Description-Content-Type");
    m.keywords = mail_headers::get_first_value(msg, "Keywords");
    m.home_page = mail_headers::get_first_value(msg, "Home-Page");
    m.download_url = mail_headers::get_first_value(msg, "Download-URL");
    m.author = mail_headers::get_first_value(msg, "Author");
    m.author_email = mail_headers::get_first_value(msg, "Author-Email");
    m.maintainer = mail_headers::get_first_value(msg, "Maintainer");
    m.maintainer_email = mail_headers::get_first_value(msg, "Maintainer-Email");
    m.license = mail_headers::get_first_value(msg, "License");
    m.license_expression = mail_headers::get_first_value(msg, "License-Expression");
    m.license_files = mail_headers::get_all_values(msg, "License-File");
    m.classifiers = mail_headers::get_all_values(msg, "Classifier");
    m.requires_dist = mail_headers::get_all_values(msg, "Requires-Dist");
    m.provides_dist = mail_headers::get_all_values(msg, "Provides-Dist");
    m.obsoletes_dist = mail_headers::get_all_values(msg, "Obsoletes-Dist");
    m.requires_python = mail_headers::get_first_value(msg, "Requires-Python");
    m.requires_external = mail_headers::get_all_values(msg, "Requires-External");
    for (const auto& raw_url : mail_headers::get_all_values(msg, "Project-URL")) {
        m.project_urls.push_back(ProjectUrls::parse_entry(raw_url));
    }
    m.provides_extra = mail_headers::get_all_values(msg, "Provides-Extra");
    m.import_names = mail_headers::get_all_values(msg, "Import-Name");
    m.import_namespaces = mail_headers::get_all_values(msg, "Import-Namespace");
    m.dynamic = mail_headers::get_all_values(msg, "Dynamic");

    for (const auto& imp : m.import_names) {
        if (std::find(m.import_namespaces.begin(), m.import_namespaces.end(), imp) != m.import_namespaces.end()) {
            throw MetadataError(MetadataError::Kind::DuplicateImportName,
                                "`Import-Name` and `Import-Namespace` must not both contain `" + imp + "`",
                                imp);
        }
    }
    return m;
}

ResolutionMetadata Metadata23::parse_resolution(std::string_view content) {
    if (auto mv = mail_headers::get_first_value(mail_headers::parse_message(content), "Metadata-Version")) {
        auto parsed = MetadataVersion::parse(*mv);
        if (parsed < MetadataVersion{2, 2}) {
            throw MetadataError(MetadataError::Kind::UnsupportedMetadataVersion,
                                std::string("Reading metadata from `PKG-INFO` requires Metadata 2.2 or later (found: ") +
                                    *mv + ")",
                                "Metadata-Version");
        }
    }
    return ResolutionMetadata::from_core_metadata(CoreMetadata::parse(content));
}

std::string Metadata23::core_metadata_format() const {
    if (!metadata_version.empty()) {
        return parse_metadata_version(metadata_version);
    }
    return "2.3";
}

// ============================================================================
// Metadata10
// ============================================================================

Metadata10 Metadata10::parse_pkg_info(std::string_view content) {
    auto msg = mail_headers::parse_message(content);
    Metadata10 m10;
    auto name = mail_headers::get_first_value(msg, "Name");
    if (!name) {
        throw MetadataError(MetadataError::Kind::FieldNotFound, "Metadata field Name not found", "Name");
    }
    m10.name = PackageName::parse(*name);
    auto ver = mail_headers::get_first_value(msg, "Version");
    if (ver) {
        m10.version = *ver;
    }
    return m10;
}

} // namespace yv::pypi
