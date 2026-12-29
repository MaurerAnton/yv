// Реализация PEP 691 JSON Simple API и PEP 792 ProjectStatus

#include "yv/pypi_types/simple_json.hpp"

#include <algorithm>
#include <cctype>

namespace yv::pypi {

// ============================================================================
// project_status
// ============================================================================

namespace project_status {

std::optional<Status> status_from_str(std::string_view s) {
    if (s == "active")      return Status::Active;
    if (s == "archived")    return Status::Archived;
    if (s == "quarantined") return Status::Quarantined;
    if (s == "deprecated")  return Status::Deprecated;
    return std::nullopt;
}

std::string_view to_string(Status s) {
    switch (s) {
    case Status::Active:      return "active";
    case Status::Archived:    return "archived";
    case Status::Quarantined: return "quarantined";
    case Status::Deprecated:  return "deprecated";
    }
    return "active";
}

ProjectStatus ProjectStatus::from_json(const nlohmann::json& j) {
    ProjectStatus ps;
    if (!j.is_object()) return ps;
    if (auto it = j.find("status"); it != j.end() && it->is_string()) {
        // Неизвестный статус по спецификации uv трактуется как Active.
        if (auto parsed = status_from_str(it->get<std::string>())) {
            ps.status = *parsed;
        } else {
            ps.status = Status::Active;
        }
    }
    if (auto it = j.find("reason"); it != j.end() && it->is_string()) {
        ps.reason = SmallString(it->get<std::string>());
    }
    return ps;
}

nlohmann::json ProjectStatus::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    j["status"] = to_string(status);
    if (reason) {
        j["reason"] = reason->str();
    }
    return j;
}

} // namespace project_status

// ============================================================================
// Вспомогательные функции
// ============================================================================

namespace {

std::string parse_iso8601_local(std::string_view s, std::optional<std::chrono::system_clock::time_point>& out) {
    // Поддержка форматов RFC 3339 / ISO 8601: YYYY-MM-DDTHH:MM:SS[.ffffff][Z|+HH:MM]
    // Парсим без зависимости от C++20 std::chrono::parse (поддержка не везде стабильна в GCC).
    auto parse_digits = [&](std::size_t offset, std::size_t count) -> std::optional<int> {
        if (offset + count > s.size()) return std::nullopt;
        int v = 0;
        for (std::size_t i = 0; i < count; ++i) {
            char c = s[offset + i];
            if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
            v = v * 10 + (c - '0');
        }
        return v;
    };

    auto year = parse_digits(0, 4);
    if (!year || s.size() < 19 || s[4] != '-' || s[7] != '-' || (s[10] != 'T' && s[10] != ' ') ||
        s[13] != ':' || s[16] != ':') {
        return std::string(s);
    }
    auto month = parse_digits(5, 2);
    auto day = parse_digits(8, 2);
    auto hour = parse_digits(11, 2);
    auto minute = parse_digits(14, 2);
    auto second = parse_digits(17, 2);
    if (!month || !day || !hour || !minute || !second) return std::string(s);

    std::size_t pos = 19;
    double frac = 0.0;
    if (pos < s.size() && s[pos] == '.') {
        ++pos;
        double scale = 0.1;
        while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
            frac += (s[pos] - '0') * scale;
            scale *= 0.1;
            ++pos;
        }
    }

    // Нормализация даты в days from civil (Howard Hinnant algorithm).
    int y = *year;
    unsigned m = static_cast<unsigned>(*month);
    unsigned d = static_cast<unsigned>(*day);
    y -= (m <= 2);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = static_cast<long long>(era) * 146097 + static_cast<long long>(doe) - 719468LL;

    long long secs = days * 86400LL + *hour * 3600LL + *minute * 60LL + *second;

    // Учёт часового пояса (Z или ±HH:MM).
    if (pos < s.size() && (s[pos] == 'Z' || s[pos] == 'z')) {
        // UTC, смещение 0.
    } else if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) {
        int sign = (s[pos] == '+') ? 1 : -1;
        auto tz_h = parse_digits(pos + 1, 2);
        auto tz_m = (pos + 4 <= s.size() && s[pos + 3] == ':') ? parse_digits(pos + 4, 2)
                                                               : parse_digits(pos + 3, 2);
        if (tz_h && tz_m) {
            long long off = sign * (*tz_h * 3600LL + *tz_m * 60LL);
            secs -= off;
        }
    }

    auto dur = std::chrono::duration_cast<std::chrono::system_clock::duration>(
        std::chrono::seconds(secs) +
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::duration<double>(frac)));
    out = std::chrono::system_clock::time_point(dur);
    return std::string(s);
}

} // namespace

// ============================================================================
// CoreMetadataField
// ============================================================================

CoreMetadataField CoreMetadataField::from_json(const nlohmann::json& j) {
    if (j.is_boolean()) {
        return CoreMetadataField::from_bool(j.get<bool>());
    }
    if (j.is_object() || j.is_array()) {
        return CoreMetadataField::from_hashes(Hashes::from_json(j));
    }
    throw HashError{
        HashError::Kind::InvalidFormat,
        "Expected a boolean or hash map for core-metadata field"
    };
}

nlohmann::json CoreMetadataField::to_json() const {
    if (kind == Kind::Bool) {
        return nlohmann::json(is_available);
    }
    return hashes.to_json();
}

// ============================================================================
// Yanked
// ============================================================================

Yanked Yanked::from_json(const nlohmann::json& j) {
    if (j.is_boolean()) {
        return Yanked::from_bool(j.get<bool>());
    }
    if (j.is_string()) {
        return Yanked::from_reason(SmallString(j.get<std::string>()));
    }
    throw std::runtime_error("Expected a boolean or string for `yanked` field");
}

nlohmann::json Yanked::to_json() const {
    if (kind == Kind::Bool) {
        return nlohmann::json(value);
    }
    return nlohmann::json(reason.str());
}

// ============================================================================
// SimpleMetadatum
// ============================================================================

SimpleMetadatum SimpleMetadatum::from_json(const nlohmann::json& j) {
    if (!j.is_object()) {
        throw std::runtime_error("Expected JSON object for Simple API file entry");
    }
    SimpleMetadatum m;

    if (auto it = j.find("core-metadata"); it != j.end() && !it->is_null()) {
        m.core_metadata = (it->is_string())
            ? std::optional<CoreMetadataField>(CoreMetadataField::from_hashes(Hashes::parse(it->get<std::string>())))
            : std::optional<CoreMetadataField>(CoreMetadataField::from_json(*it));
    } else if (auto dit = j.find("data-dist-info-metadata"); dit != j.end() && !dit->is_null()) {
        m.core_metadata = (dit->is_string())
            ? std::optional<CoreMetadataField>(CoreMetadataField::from_hashes(Hashes::parse(dit->get<std::string>())))
            : std::optional<CoreMetadataField>(CoreMetadataField::from_json(*dit));
    }
    if (auto it = j.find("dist-info-metadata"); it != j.end() && !it->is_null()) {
        if (it->is_string()) m.dist_info_metadata = it->get<std::string>();
    }
    if (auto it = j.find("filename"); it != j.end() && it->is_string()) {
        m.filename = it->get<std::string>();
    }
    if (auto it = j.find("hashes"); it != j.end() && !it->is_null()) {
        m.hashes = Hashes::from_json(*it);
    }
    if (auto it = j.find("requires-python"); it != j.end() && it->is_string()) {
        m.requires_python_raw = it->get<std::string>();
        try {
            m.requires_python = VersionSpecifiers::parse(*m.requires_python_raw);
        } catch (const std::exception&) {
            // Оставляем только сырую строку при ошибке разбора спецификатора.
        }
    }
    if (auto it = j.find("size"); it != j.end() && it->is_number_unsigned()) {
        m.size = it->get<uint64_t>();
    } else if (auto sit = j.find("size"); sit != j.end() && sit->is_number_integer() && sit->get<int64_t>() >= 0) {
        m.size = static_cast<uint64_t>(sit->get<int64_t>());
    }
    if (auto it = j.find("upload-time"); it != j.end() && it->is_string()) {
        m.upload_time = parse_iso8601_local(it->get<std::string>(), m.upload_time_tp);
    }
    if (auto it = j.find("url"); it != j.end() && it->is_string()) {
        m.url = it->get<std::string>();
    }
    if (auto it = j.find("yanked"); it != j.end() && !it->is_null()) {
        m.yanked = Yanked::from_json(*it);
    }

    return m;
}

nlohmann::json SimpleMetadatum::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    j["filename"] = filename;
    j["hashes"] = hashes.to_json();
    j["url"] = url;
    if (core_metadata) {
        j["core-metadata"] = core_metadata->to_json();
    }
    if (requires_python) {
        j["requires-python"] = requires_python->to_string();
    } else if (requires_python_raw) {
        j["requires-python"] = *requires_python_raw;
    }
    if (size) {
        j["size"] = *size;
    }
    if (upload_time) {
        j["upload-time"] = *upload_time;
    }
    if (yanked) {
        j["yanked"] = yanked->to_json();
    }
    return j;
}

// ============================================================================
// SimpleJson
// ============================================================================

SimpleJson SimpleJson::parse(std::string_view json_str) {
    return from_json(nlohmann::json::parse(json_str));
}

SimpleJson SimpleJson::from_json(const nlohmann::json& j) {
    if (!j.is_object()) {
        throw std::runtime_error("Expected JSON object for PEP 691 Simple API response");
    }
    SimpleJson sj;
    if (auto it = j.find("meta"); it != j.end() && it->is_object()) {
        if (auto mv = it->find("api-version"); mv != it->end() && mv->is_string()) {
            sj.meta_version = mv->get<std::string>();
        }
    }
    if (auto ps = j.find("project-status"); ps != j.end() && ps->is_object()) {
        sj.project_status = project_status::ProjectStatus::from_json(*ps);
    }
    if (auto vers = j.find("versions"); vers != j.end() && vers->is_array()) {
        for (const auto& v : *vers) {
            if (v.is_string()) sj.versions.push_back(v.get<std::string>());
        }
    }
    if (auto files = j.find("files"); files != j.end() && files->is_array()) {
        sj.files.reserve(files->size());
        for (const auto& f : *files) {
            sj.files.push_back(SimpleMetadatum::from_json(f));
        }
    }
    if (auto urls = j.find("project-urls"); urls != j.end() && urls->is_array()) {
        for (const auto& u : *urls) {
            if (u.is_object()) {
                for (auto it = u.begin(); it != u.end(); ++it) {
                    if (it.value().is_string()) {
                        sj.project_urls.emplace_back(it.key(), it.value().get<std::string>());
                    }
                }
            }
        }
    }
    return sj;
}

nlohmann::json SimpleJson::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    nlohmann::json meta = nlohmann::json::object();
    meta["api-version"] = meta_version.empty() ? "1.4" : meta_version;
    j["meta"] = std::move(meta);
    if (!project_status.is_active() || project_status.reason) {
        j["project-status"] = project_status.to_json();
    }
    nlohmann::json vers = nlohmann::json::array();
    for (const auto& v : versions) vers.push_back(v);
    j["versions"] = std::move(vers);
    nlohmann::json fls = nlohmann::json::array();
    for (const auto& f : files) fls.push_back(f.to_json());
    j["files"] = std::move(fls);
    if (!project_urls.empty()) {
        nlohmann::json urls = nlohmann::json::array();
        for (const auto& [k, v] : project_urls) {
            urls.push_back(nlohmann::json::object({{k, v}}));
        }
        j["project-urls"] = std::move(urls);
    }
    return j;
}

std::string SimpleJson::to_string() const {
    return to_json().dump();
}

// ============================================================================
// SimpleDetailMetadata
// ============================================================================

SimpleDetailMetadata SimpleDetailMetadata::from_json(const nlohmann::json& j) {
    SimpleDetailMetadata detail;
    if (!j.is_object()) return detail;
    if (auto ps = j.find("project-status"); ps != j.end() && ps->is_object()) {
        detail.project_status = project_status::ProjectStatus::from_json(*ps);
    }
    if (auto files = j.find("files"); files != j.end() && files->is_array()) {
        detail.files.reserve(files->size());
        for (const auto& f : *files) {
            detail.files.push_back(SimpleMetadatum::from_json(f));
        }
    }
    return detail;
}

nlohmann::json SimpleDetailMetadata::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    j["project-status"] = project_status.to_json();
    nlohmann::json files_arr = nlohmann::json::array();
    for (const auto& f : files) {
        files_arr.push_back(f.to_json());
    }
    j["files"] = std::move(files_arr);
    return j;
}

} // namespace yv::pypi
