// yv-audit: сервис OSV.dev (querybatch + /v1/vulns/{id}), libcurl HTTP-транспорт,
// дисковый кэш CacheBucket::Osv, дедупликация по алиасам, PEP 792 ProjectStatusAudit
#include "yv/audit.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <unordered_set>

#include <curl/curl.h>
#include <nlohmann/json.hpp>

namespace yv::audit {

namespace {

using json = nlohmann::json;

// ============================================================================
// Хэширование для кэша querybatch (FNV-1a 64-bit + hex-кодирование)
// ============================================================================

std::string hex_hash(std::string_view data) {
    uint64_t h1 = 14695981039346656037ULL;
    uint64_t h2 = 1099511628211ULL;
    for (unsigned char c : data) {
        h1 ^= static_cast<uint64_t>(c);
        h1 *= 1099511628211ULL;
        h2 = (h2 * 1315423911ULL) ^ (static_cast<uint64_t>(c) + 0x9e3779b97f4a7c15ULL);
    }
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%016llx%016llx",
                  static_cast<unsigned long long>(h1),
                  static_cast<unsigned long long>(h2));
    return std::string(buf);
}

// Санитизация идентификатора уязвимости для безопасного использования в имени файла кэша
std::string sanitize_cache_filename(std::string_view id) {
    std::string out;
    out.reserve(id.size());
    for (char c : id) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            out.push_back(c);
        } else {
            out.push_back('_');
        }
    }
    if (out.empty() || out == "." || out == "..") {
        out = "unknown";
    }
    return out;
}

// ============================================================================
// libcurl HTTP-транспорт (ZERO std::system / popen)
// ============================================================================

size_t curl_write_cb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    const size_t total = size * nmemb;
    auto* body = static_cast<std::string*>(userdata);
    body->append(ptr, total);
    return total;
}

size_t curl_header_cb(char* buffer, size_t size, size_t nitems, void* userdata) {
    const size_t total = size * nitems;
    auto* headers = static_cast<std::vector<std::string>*>(userdata);
    if (headers) {
        std::string line(buffer, total);
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
            line.pop_back();
        }
        if (!line.empty()) {
            headers->push_back(std::move(line));
        }
    }
    return total;
}

std::string curl_http_transport(int timeout_seconds,
                                const std::string& method,
                                const std::string& url,
                                const std::optional<std::string>& body,
                                std::vector<std::string>& response_headers) {
    static std::once_flag init_flag;
    std::call_once(init_flag, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });

    CURL* curl = curl_easy_init();
    if (!curl) {
        throw OsvError(OsvError::Kind::Http, "Failed to initialize libcurl");
    }

    std::string response_body;
    struct curl_slist* req_headers = nullptr;
    req_headers = curl_slist_append(req_headers, "Accept: application/json");
    req_headers = curl_slist_append(req_headers, "User-Agent: yv-audit/0.14.0");
    if (method == "POST" || body.has_value()) {
        req_headers = curl_slist_append(req_headers, "Content-Type: application/json");
        // Отключаем Expect: 100-continue для ускорения небольших POST-запросов
        req_headers = curl_slist_append(req_headers, "Expect:");
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, req_headers);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "yv-audit/0.14.0");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeout_seconds));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(std::min(timeout_seconds, 10)));
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response_body);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, curl_header_cb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &response_headers);

    if (method == "POST" || body.has_value()) {
        const std::string empty_body;
        const std::string& payload = body.has_value() ? *body : empty_body;
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE,
                         static_cast<curl_off_t>(payload.size()));
    } else {
        curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    }

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    curl_slist_free_all(req_headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        throw OsvError(OsvError::Kind::Http,
                       std::string("HTTP request failed: ") + curl_easy_strerror(res));
    }
    if (http_code >= 400) {
        throw OsvError(OsvError::Kind::Http,
                       "HTTP error status " + std::to_string(http_code) +
                           " from " + url);
    }
    return response_body;
}

// Извлечь CVSS-оценку из JSON-массива `severity` OSV-записи или `database_specific.severity`
std::optional<CvssScore> extract_cvss_from_osv_json(const json& j) {
    // 1. Поле "severity": [{"type": "CVSS_V3", "score": "CVSS:3.1/..."}]
    if (j.contains("severity") && j["severity"].is_array()) {
        std::optional<CvssScore> best;
        for (const auto& entry : j["severity"]) {
            if (!entry.is_object()) continue;
            if (!entry.contains("score") || !entry["score"].is_string()) continue;
            auto parsed = parse_cvss(entry["score"].get<std::string>());
            if (entry.contains("type") && entry["type"].is_string()) {
                parsed.severity_type = entry["type"].get<std::string>();
            }
            if (!parsed.valid()) continue;
            if (!best.has_value() ||
                (parsed.base_score.value_or(-1.0) >
                 best->base_score.value_or(-1.0))) {
                best = std::move(parsed);
            }
        }
        if (best.has_value()) return best;
    }

    // 2. Fallback: database_specific.severity (строка "HIGH"/"CRITICAL"/...)
    if (j.contains("database_specific") && j["database_specific"].is_object()) {
        const auto& db = j["database_specific"];
        if (db.contains("cvss") && db["cvss"].is_string()) {
            auto parsed = parse_cvss(db["cvss"].get<std::string>());
            if (parsed.valid()) return parsed;
        }
        if (db.contains("severity") && db["severity"].is_string()) {
            if (auto sev = parse_severity(db["severity"].get<std::string>());
                sev.has_value()) {
                CvssScore cs;
                cs.base_severity = *sev;
                return cs;
            }
        }
    }
    return std::nullopt;
}

// Дедупликация сырых OSV-записей для одной зависимости (паритет с Vulnerability::deduplicate)
std::vector<OsvVulnerabilityRecord> deduplicate_osv_records(
    const std::vector<OsvVulnerabilityRecord>& records) {
    auto record_ids = [](const OsvVulnerabilityRecord& r) {
        std::unordered_set<std::string> set;
        set.insert(r.id);
        if (r.aliases.has_value()) {
            for (const auto& a : *r.aliases) set.insert(a);
        }
        return set;
    };

    auto group_overlaps = [](const OsvVulnerabilityRecord& group,
                             const std::unordered_set<std::string>& incoming) {
        if (incoming.contains(group.id)) return true;
        if (group.aliases.has_value()) {
            for (const auto& a : *group.aliases) {
                if (incoming.contains(a)) return true;
            }
        }
        return false;
    };

    std::vector<OsvVulnerabilityRecord> groups;
    for (const auto& record : records) {
        auto ids = record_ids(record);
        size_t first = groups.size();
        for (size_t i = 0; i < groups.size(); ++i) {
            if (group_overlaps(groups[i], ids)) {
                first = i;
                break;
            }
        }

        OsvVulnerabilityRecord newest = record;
        std::vector<OsvVulnerabilityRecord> kept;
        kept.reserve(groups.size() + 1);
        for (size_t i = 0; i < groups.size(); ++i) {
            if (i >= first && group_overlaps(groups[i], ids)) {
                OsvVulnerabilityRecord other = std::move(groups[i]);
                // Выбираем более свежую запись по modified; при равенстве — меньший id
                bool other_wins = false;
                if (other.modified > newest.modified) {
                    other_wins = true;
                } else if (other.modified == newest.modified &&
                           other.id < newest.id) {
                    other_wins = true;
                }
                if (other_wins) {
                    std::swap(newest, other);
                }
                if (!newest.aliases.has_value()) {
                    newest.aliases = std::vector<std::string>{};
                }
                newest.aliases->push_back(other.id);
                if (other.aliases.has_value()) {
                    for (const auto& oa : *other.aliases) {
                        newest.aliases->push_back(oa);
                    }
                }
                newest.aliases->erase(
                    std::remove(newest.aliases->begin(), newest.aliases->end(),
                                newest.id),
                    newest.aliases->end());
                std::sort(newest.aliases->begin(), newest.aliases->end());
                newest.aliases->erase(
                    std::unique(newest.aliases->begin(), newest.aliases->end()),
                    newest.aliases->end());
            } else {
                kept.push_back(std::move(groups[i]));
            }
        }
        kept.insert(kept.begin() + static_cast<std::ptrdiff_t>(first),
                    std::move(newest));
        groups = std::move(kept);
    }
    return groups;
}

// Проверить свежесть файла кэша по времени последнего изменения (mtime)
bool cache_file_fresh(const std::filesystem::path& p, int64_t ttl_seconds) {
    if (ttl_seconds <= 0) return true;
    std::error_code ec;
    auto ftime = std::filesystem::last_write_time(p, ec);
    if (ec) return false;
    auto now = std::filesystem::file_time_type::clock::now();
    auto age = std::chrono::duration_cast<std::chrono::seconds>(now - ftime).count();
    return age <= ttl_seconds;
}

} // namespace

// ============================================================================
// OSV фильтры и парсеры структурных типов
// ============================================================================

bool osv_filter_matches(OsvFilter filter, std::string_view id) noexcept {
    switch (filter) {
        case OsvFilter::All:
            return true;
        case OsvFilter::Malware:
            return id.size() >= 4 && id.compare(0, 4, "MAL-") == 0;
    }
    return false;
}

OsvRangeType parse_osv_range_type(std::string_view s) noexcept {
    if (s == "SEMVER") return OsvRangeType::Semver;
    if (s == "ECOSYSTEM") return OsvRangeType::Ecosystem;
    if (s == "GIT") return OsvRangeType::Git;
    return OsvRangeType::Other;
}

OsvReferenceType parse_osv_reference_type(std::string_view s) noexcept {
    if (s == "ADVISORY") return OsvReferenceType::Advisory;
    if (s == "ARTICLE") return OsvReferenceType::Article;
    if (s == "DETECTION") return OsvReferenceType::Detection;
    if (s == "DISCUSSION") return OsvReferenceType::Discussion;
    if (s == "REPORT") return OsvReferenceType::Report;
    if (s == "FIX") return OsvReferenceType::Fix;
    if (s == "INTRODUCED") return OsvReferenceType::Introduced;
    if (s == "PACKAGE") return OsvReferenceType::Package;
    if (s == "EVIDENCE") return OsvReferenceType::Evidence;
    if (s == "WEB") return OsvReferenceType::Web;
    return OsvReferenceType::Other;
}

std::vector<std::string> OsvVulnerabilityRecord::all_ids() const {
    std::vector<std::string> out;
    out.push_back(id);
    if (aliases.has_value()) {
        for (const auto& a : *aliases) {
            out.push_back(a);
        }
    }
    return out;
}

// ============================================================================
// Разбор JSON-ответов OSV API
// ============================================================================

std::optional<OsvVulnerabilityRecord> parse_osv_vulnerability_json(
    std::string_view json_body) {
    json j;
    try {
        j = json::parse(json_body.begin(), json_body.end());
    } catch (...) {
        return std::nullopt;
    }
    if (!j.is_object()) return std::nullopt;
    if (!j.contains("id") || !j["id"].is_string()) return std::nullopt;
    if (!j.contains("modified") || !j["modified"].is_string()) return std::nullopt;

    auto modified = Timestamp::parse(j["modified"].get<std::string>());
    if (!modified) return std::nullopt;

    OsvVulnerabilityRecord rec;
    rec.id = j["id"].get<std::string>();
    rec.modified = *modified;

    if (j.contains("schema_version") && j["schema_version"].is_string()) {
        rec.schema_version = j["schema_version"].get<std::string>();
    }
    if (j.contains("summary") && j["summary"].is_string()) {
        rec.summary = j["summary"].get<std::string>();
    }
    if (j.contains("details") && j["details"].is_string()) {
        rec.details = j["details"].get<std::string>();
    }
    if (j.contains("published") && j["published"].is_string()) {
        auto pub = Timestamp::parse(j["published"].get<std::string>());
        if (!pub) return std::nullopt;
        rec.published = *pub;
    }
    if (j.contains("withdrawn") && j["withdrawn"].is_string()) {
        auto wd = Timestamp::parse(j["withdrawn"].get<std::string>());
        if (wd) rec.withdrawn = *wd;
    }
    if (j.contains("aliases") && j["aliases"].is_array()) {
        std::vector<std::string> aliases;
        for (const auto& a : j["aliases"]) {
            if (!a.is_string()) return std::nullopt;
            aliases.push_back(a.get<std::string>());
        }
        rec.aliases = std::move(aliases);
    }
    if (j.contains("affected") && j["affected"].is_array()) {
        std::vector<OsvAffected> affected_list;
        for (const auto& aff_json : j["affected"]) {
            if (!aff_json.is_object()) return std::nullopt;
            OsvAffected aff;
            if (aff_json.contains("package") && aff_json["package"].is_object()) {
                const auto& p = aff_json["package"];
                OsvPackage pkg;
                if (p.contains("name") && p["name"].is_string()) {
                    pkg.name = p["name"].get<std::string>();
                }
                if (p.contains("ecosystem") && p["ecosystem"].is_string()) {
                    pkg.ecosystem = p["ecosystem"].get<std::string>();
                }
                aff.package = std::move(pkg);
            }
            if (aff_json.contains("ranges") && aff_json["ranges"].is_array()) {
                std::vector<OsvRange> ranges;
                for (const auto& r_json : aff_json["ranges"]) {
                    if (!r_json.is_object()) return std::nullopt;
                    OsvRange range;
                    if (r_json.contains("type") && r_json["type"].is_string()) {
                        range.range_type =
                            parse_osv_range_type(r_json["type"].get<std::string>());
                    }
                    if (r_json.contains("events") && r_json["events"].is_array()) {
                        for (const auto& ev_json : r_json["events"]) {
                            if (!ev_json.is_object()) return std::nullopt;
                            // По схеме OSV каждый event содержит ровно одно поле типа
                            if (ev_json.contains("introduced") &&
                                ev_json["introduced"].is_string()) {
                                range.events.push_back(
                                    OsvEvent{OsvEvent::Kind::Introduced,
                                             ev_json["introduced"].get<std::string>()});
                            } else if (ev_json.contains("fixed") &&
                                       ev_json["fixed"].is_string()) {
                                range.events.push_back(
                                    OsvEvent{OsvEvent::Kind::Fixed,
                                             ev_json["fixed"].get<std::string>()});
                            } else if (ev_json.contains("last_affected") &&
                                       ev_json["last_affected"].is_string()) {
                                range.events.push_back(
                                    OsvEvent{OsvEvent::Kind::LastAffected,
                                             ev_json["last_affected"].get<std::string>()});
                            } else if (ev_json.contains("limit") &&
                                       ev_json["limit"].is_string()) {
                                range.events.push_back(
                                    OsvEvent{OsvEvent::Kind::Limit,
                                             ev_json["limit"].get<std::string>()});
                            } else {
                                // Неизвестное или пустое событие
                                range.events.push_back(OsvEvent{OsvEvent::Kind::Unknown, ""});
                            }
                        }
                    }
                    ranges.push_back(std::move(range));
                }
                aff.ranges = std::move(ranges);
            }
            affected_list.push_back(std::move(aff));
        }
        rec.affected = std::move(affected_list);
    }
    if (j.contains("references") && j["references"].is_array()) {
        std::vector<OsvReference> refs;
        for (const auto& ref_json : j["references"]) {
            if (!ref_json.is_object()) return std::nullopt;
            if (!ref_json.contains("url") || !ref_json["url"].is_string()) {
                return std::nullopt;
            }
            OsvReference ref;
            if (ref_json.contains("type") && ref_json["type"].is_string()) {
                ref.reference_type =
                    parse_osv_reference_type(ref_json["type"].get<std::string>());
            }
            ref.url = ref_json["url"].get<std::string>();
            // Проверяем валидность URL по схеме (аналогично SafeUrl<Raw>)
            if (!DisplaySafeUrl::parse_relaxed(ref.url).raw().empty()) {
                refs.push_back(std::move(ref));
            } else {
                return std::nullopt;
            }
        }
        rec.references = std::move(refs);
    }

    rec.cvss = extract_cvss_from_osv_json(j);
    return rec;
}

std::optional<std::vector<OsvQueryBatchResult>> parse_osv_query_batch_json(
    std::string_view json_body) {
    json j;
    try {
        j = json::parse(json_body.begin(), json_body.end());
    } catch (...) {
        return std::nullopt;
    }
    if (!j.is_object() || !j.contains("results") || !j["results"].is_array()) {
        return std::nullopt;
    }

    std::vector<OsvQueryBatchResult> results;
    results.reserve(j["results"].size());
    for (const auto& r_json : j["results"]) {
        if (!r_json.is_object()) return std::nullopt;
        OsvQueryBatchResult res;
        if (r_json.contains("vulns") && r_json["vulns"].is_array()) {
            for (const auto& v : r_json["vulns"]) {
                if (!v.is_object() || !v.contains("id") || !v["id"].is_string()) {
                    return std::nullopt;
                }
                res.vuln_ids.push_back(v["id"].get<std::string>());
            }
        }
        if (r_json.contains("next_page_token") &&
            r_json["next_page_token"].is_string()) {
            res.next_page_token = r_json["next_page_token"].get<std::string>();
        }
        results.push_back(std::move(res));
    }
    return results;
}

// ============================================================================
// Преобразование OSV-записи в Finding (паритет с vulnerability_to_finding)
// ============================================================================

Finding osv_record_to_finding(
    const Dependency& dependency,
    OsvVulnerabilityRecord record,
    const std::unordered_set<VulnerabilityID>& advisory_ids) {
    // 1. Выбор ссылки: первый ADVISORY, затем первый WEB, затем https://osv.dev/vulnerability/{id}
    std::optional<DisplaySafeUrl> link;
    if (record.references.has_value()) {
        const OsvReference* chosen = nullptr;
        for (const auto& ref : *record.references) {
            if (ref.reference_type == OsvReferenceType::Advisory) {
                chosen = &ref;
                break;
            }
        }
        if (!chosen) {
            for (const auto& ref : *record.references) {
                if (ref.reference_type == OsvReferenceType::Web) {
                    chosen = &ref;
                    break;
                }
            }
        }
        if (chosen) {
            try {
                link = DisplaySafeUrl::parse_relaxed(chosen->url);
            } catch (...) {
                link = std::nullopt;
            }
        }
    }
    if (!link.has_value()) {
        link = DisplaySafeUrl::parse_relaxed(
            "https://osv.dev/vulnerability/" + record.id);
    }

    // 2. Извлечение fix_versions из ECOSYSTEM-диапазонов для совпадающего PyPI-пакета
    std::vector<Version> fix_versions;
    if (record.affected.has_value()) {
        for (const auto& affected : *record.affected) {
            if (!affected.package.has_value()) continue;
            const auto& pkg = *affected.package;
            if (pkg.ecosystem != "PyPI") continue;
            auto parsed_name = PackageName::try_parse(pkg.name);
            if (!parsed_name || *parsed_name != dependency.name()) continue;

            if (!affected.ranges.has_value()) continue;
            for (const auto& range : *affected.ranges) {
                if (range.range_type != OsvRangeType::Ecosystem) continue;
                for (const auto& event : range.events) {
                    if (event.kind != OsvEvent::Kind::Fixed) continue;
                    try {
                        fix_versions.push_back(Version::parse(event.value));
                    } catch (...) {
                        // Пропускаем невалидные (не-PEP 440) версии согласно upstream
                    }
                }
            }
        }
    }

    // 3. Определение первичного ID и алиасов
    VulnerabilityID id(record.id);
    std::vector<VulnerabilityID> aliases;
    if (record.aliases.has_value()) {
        aliases.reserve(record.aliases->size());
        for (const auto& a : *record.aliases) {
            aliases.emplace_back(a);
        }
    }

    // Выбираем наиболее приоритетный alias (PYSEC < GHSA < CVE, при равенстве — лексикографически),
    // если он присутствует в advisory_ids.
    auto id_better = [](const VulnerabilityID& a, const VulnerabilityID& b) {
        int pa = a.source_priority();
        int pb = b.source_priority();
        if (pa != pb) return pa < pb;
        return a < b;
    };
    std::optional<size_t> primary_idx;
    for (size_t i = 0; i < aliases.size(); ++i) {
        if (!advisory_ids.contains(aliases[i])) continue;
        if (!primary_idx.has_value() || id_better(aliases[i], aliases[*primary_idx])) {
            primary_idx = i;
        }
    }
    if (primary_idx.has_value() && id_better(aliases[*primary_idx], id)) {
        std::swap(id, aliases[*primary_idx]);
        std::sort(aliases.begin(), aliases.end());
    }

    // 4. Нормализация summary
    auto summary = Vulnerability::normalize_summary(std::move(record.summary));

    Vulnerability vuln;
    vuln.dependency = dependency;
    vuln.id = std::move(id);
    vuln.summary = std::move(summary);
    vuln.description = std::move(record.details);
    vuln.link = std::move(link);
    vuln.fix_versions = std::move(fix_versions);
    vuln.aliases = std::move(aliases);
    vuln.published = record.published;
    vuln.modified = record.modified;
    vuln.withdrawn = record.withdrawn;
    vuln.cvss = std::move(record.cvss);
    if (vuln.cvss.has_value() && vuln.cvss->base_severity.has_value()) {
        vuln.severity = vuln.cvss->base_severity;
    }
    vuln.sync_compat_fields();

    return Finding::make_vulnerability(std::move(vuln));
}

// ============================================================================
// OsvService
// ============================================================================

OsvService::OsvService(yv::cache::Cache cache, OsvClientOptions options)
    : cache_(std::move(cache)), options_(std::move(options)) {
    std::string base = options_.base_url.value_or(std::string(OSV_API_BASE));
    base_url_ = std::move(base);
    const int timeout = options_.timeout_seconds;
    transport_ = [timeout](const std::string& method,
                           const std::string& url,
                           const std::optional<std::string>& body,
                           std::vector<std::string>& headers) {
        return curl_http_transport(timeout, method, url, body, headers);
    };
}

OsvService::OsvService(
    yv::cache::Cache cache,
    OsvClientOptions options,
    std::function<std::string(const std::string&,
                              const std::string&,
                              const std::optional<std::string>&,
                              std::vector<std::string>&)>
        transport)
    : cache_(std::move(cache)),
      options_(std::move(options)),
      transport_(std::move(transport)) {
    base_url_ = options_.base_url.value_or(std::string(OSV_API_BASE));
}

std::string OsvService::build_url(std::string_view relative_path) const {
    std::string rel(relative_path);
    while (!rel.empty() && rel.front() == '/') {
        rel.erase(rel.begin());
    }
    if (base_url_.empty()) {
        return std::string(OSV_API_BASE) + rel;
    }
    if (base_url_.back() == '/') {
        return base_url_ + rel;
    }
    return base_url_ + "/" + rel;
}

std::filesystem::path OsvService::vuln_cache_entry(const std::string& id) const {
    const auto bucket = cache_.bucket(yv::cache::CacheBucket::Osv);
    return bucket / "vulnerability" /
           (sanitize_cache_filename(id) + ".json");
}

std::optional<std::string> OsvService::read_cache(const std::string& id) const {
    if (!options_.use_cache) return std::nullopt;
    const auto path = vuln_cache_entry(id);
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    if (!ss.good() && !in.eof()) return std::nullopt;
    return ss.str();
}

void OsvService::write_cache(const std::string& id,
                             const std::string& payload) const {
    if (!options_.use_cache) return;
    const auto path = vuln_cache_entry(id);
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (out) {
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    }
}

std::string OsvService::http_request(
    const std::string& method,
    const std::string& url,
    const std::optional<std::string>& body,
    std::vector<std::string>* out_headers) {
    std::size_t attempts = options_.max_retries + 1;
    std::exception_ptr last_error;
    for (std::size_t attempt = 0; attempt < attempts; ++attempt) {
        std::vector<std::string> headers;
        try {
            std::string resp = transport_(method, url, body, headers);
            if (out_headers) *out_headers = std::move(headers);
            return resp;
        } catch (const OsvError& e) {
            last_error = std::current_exception();
            // Повторяем только при HTTP/сетевых ошибках, не при 4xx/ошибках разбора
            if (e.kind() != OsvError::Kind::Http) {
                throw;
            }
            if (attempt + 1 < attempts) {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(50 * (attempt + 1)));
            }
        } catch (...) {
            last_error = std::current_exception();
            if (attempt + 1 < attempts) {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(50 * (attempt + 1)));
            }
        }
    }
    if (last_error) {
        std::rethrow_exception(last_error);
    }
    throw OsvError(OsvError::Kind::Http, "HTTP request failed");
}

std::map<Dependency, std::unordered_set<VulnerabilityID>>
OsvService::query_identifiers(const std::vector<Dependency>& dependencies,
                              OsvFilter filter) {
    std::map<Dependency, std::unordered_set<VulnerabilityID>> result_map;
    if (dependencies.empty()) {
        return result_map;
    }

    const std::size_t batch_size =
        options_.batch_size > 0 ? options_.batch_size : OSV_QUERY_BATCH_SIZE;
    const std::string url = build_url("v1/querybatch");

    // Собираем стартовый список ожидающих запросов: (зависимость, page_token)
    std::vector<std::pair<const Dependency*, std::optional<std::string>>> pending;
    pending.reserve(dependencies.size());
    for (const auto& dep : dependencies) {
        pending.emplace_back(&dep, std::nullopt);
        result_map[dep];  // гарантируем запись для каждой зависимости (как IndexMap.entry)
    }

    // Контроль кэша для offline-режима / allow_response_cache (ключ не зависит от base_url)
    auto batch_cache_path = [this](const std::string& key) {
        return cache_.bucket(yv::cache::CacheBucket::Osv) / "querybatch" /
               (hex_hash(key) + ".json");
    };

    auto make_request_key = [](const std::vector<std::pair<const Dependency*, std::optional<std::string>>>& batch) {
        std::ostringstream ss;
        for (const auto& [dep, tok] : batch) {
            ss << dep->name().as_str() << "==" << dep->version().to_string()
               << "#" << (tok.has_value() ? *tok : "") << ";";
        }
        return ss.str();
    };

    auto parse_identifiers_from_json = [&](const std::string& body,
                                           const std::vector<std::pair<const Dependency*, std::optional<std::string>>>& batch,
                                           std::vector<std::pair<const Dependency*, std::optional<std::string>>>& next_pending) {
        auto parsed = parse_osv_query_batch_json(body);
        if (!parsed.has_value()) {
            throw OsvError(OsvError::Kind::MalformedResponse,
                           "Malformed response from OSV /v1/querybatch");
        }
        const size_t count = std::min(batch.size(), parsed->size());
        for (size_t i = 0; i < count; ++i) {
            const auto* dep = batch[i].first;
            const auto& batch_res = (*parsed)[i];
            auto& ids = result_map[*dep];
            for (const auto& raw_id : batch_res.vuln_ids) {
                if (osv_filter_matches(filter, raw_id)) {
                    ids.emplace(raw_id);
                }
            }
            if (batch_res.next_page_token.has_value()) {
                next_pending.emplace_back(dep, batch_res.next_page_token);
            }
        }
    };

    // Защита от бесконечной пагинации
    constexpr size_t kMaxPages = 10000;
    size_t pages = 0;

    while (!pending.empty()) {
        if (++pages > kMaxPages) {
            throw OsvError(OsvError::Kind::MalformedResponse,
                           "OSV pagination exceeded maximum page limit");
        }
        std::vector<std::pair<const Dependency*, std::optional<std::string>>> next_pending;

        for (size_t offset = 0; offset < pending.size(); offset += batch_size) {
            const size_t end = std::min(offset + batch_size, pending.size());
            std::vector<std::pair<const Dependency*, std::optional<std::string>>> chunk(
                pending.begin() + static_cast<std::ptrdiff_t>(offset),
                pending.begin() + static_cast<std::ptrdiff_t>(end));

            const std::string cache_key = make_request_key(chunk);
            const auto cpath = batch_cache_path(cache_key);

            bool loaded_from_cache = false;
            std::string body;
            if (options_.use_cache) {
                std::error_code ec;
                if (options_.offline) {
                    // В offline-режиме читаем только из кэша
                    if (std::filesystem::exists(cpath, ec)) {
                        std::ifstream in(cpath, std::ios::binary);
                        if (in) {
                            std::ostringstream ss;
                            ss << in.rdbuf();
                            body = ss.str();
                            loaded_from_cache = true;
                        }
                    }
                    if (!loaded_from_cache) {
                        throw OsvError(
                            OsvError::Kind::OfflineCacheMiss,
                            "Offline mode: no cached OSV querybatch result for "
                            "requested dependencies");
                    }
                } else if (options_.allow_response_cache &&
                           std::filesystem::exists(cpath, ec) &&
                           cache_file_fresh(cpath, options_.cache_ttl_seconds)) {
                    std::ifstream in(cpath, std::ios::binary);
                    if (in) {
                        std::ostringstream ss;
                        ss << in.rdbuf();
                        body = ss.str();
                        loaded_from_cache = true;
                    }
                }
            } else if (options_.offline) {
                throw OsvError(
                    OsvError::Kind::OfflineCacheMiss,
                    "Offline mode enabled with caching disabled");
            }

            if (!loaded_from_cache) {
                // Формируем JSON-запрос QueryBatchRequest
                json queries = json::array();
                for (const auto& [dep, tok] : chunk) {
                    json q = {
                        {"package",
                         {{"name", dep->name().as_str()},
                          {"ecosystem", "PyPI"}}},
                        {"version", dep->version().to_string()},
                    };
                    if (tok.has_value()) {
                        q["page_token"] = *tok;
                    }
                    queries.push_back(std::move(q));
                }
                json req = {{"queries", std::move(queries)}};
                body = http_request("POST", url, req.dump());

                // Сохраняем ответ в кэш для последующего offline-использования
                if (options_.use_cache) {
                    std::error_code ec;
                    std::filesystem::create_directories(cpath.parent_path(), ec);
                    std::ofstream out(cpath, std::ios::binary | std::ios::trunc);
                    if (out) {
                        out.write(body.data(),
                                  static_cast<std::streamsize>(body.size()));
                    }
                }
            }

            parse_identifiers_from_json(body, chunk, next_pending);
        }

        pending = std::move(next_pending);
    }

    return result_map;
}

OsvVulnerabilityRecord OsvService::fetch_vuln(const std::string& id) {
    if (options_.use_cache) {
        const auto cpath = vuln_cache_entry(id);
        std::error_code ec;
        bool use_cached = false;
        if (options_.offline) {
            use_cached = std::filesystem::exists(cpath, ec);
            if (!use_cached) {
                throw OsvError(
                    OsvError::Kind::OfflineCacheMiss,
                    "Offline mode: vulnerability `" + id + "` not found in cache");
            }
        } else if (options_.allow_response_cache &&
                   std::filesystem::exists(cpath, ec) &&
                   cache_file_fresh(cpath, options_.cache_ttl_seconds)) {
            use_cached = true;
        }

        if (use_cached) {
            if (auto cached = read_cache(id); cached.has_value()) {
                auto parsed = parse_osv_vulnerability_json(*cached);
                if (parsed.has_value()) {
                    return *parsed;
                }
            }
        }
    } else if (options_.offline) {
        throw OsvError(OsvError::Kind::OfflineCacheMiss,
                       "Offline mode enabled with caching disabled");
    }

    const std::string url = build_url("v1/vulns/" + id);
    const std::string body = http_request("GET", url, std::nullopt);

    auto parsed = parse_osv_vulnerability_json(body);
    if (!parsed.has_value()) {
        throw OsvError(OsvError::Kind::MalformedRecord,
                       "OSV returned a malformed vulnerability record for `" +
                           id + "`");
    }

    if (options_.use_cache) {
        write_cache(id, body);
    }

    return *parsed;
}

std::vector<Finding> OsvService::query_batch(
    const std::vector<Dependency>& dependencies) {
    return query_batch(dependencies, OsvFilter::All);
}

std::vector<Finding> OsvService::query_batch(
    const std::vector<Dependency>& dependencies, OsvFilter filter) {
    auto dep_vuln_ids = query_identifiers(dependencies, filter);
    if (dep_vuln_ids.empty()) return {};

    // Собираем уникальные ID уязвимостей для минимизации загрузок
    std::vector<VulnerabilityID> unique_ids;
    std::unordered_set<VulnerabilityID> seen;
    for (const auto& [dep, ids] : dep_vuln_ids) {
        for (const auto& id : ids) {
            if (seen.insert(id).second) {
                unique_ids.push_back(id);
            }
        }
    }

    std::unordered_map<VulnerabilityID, OsvVulnerabilityRecord> vuln_details;
    if (!unique_ids.empty()) {
        const size_t workers = std::min(
            std::max<size_t>(1, options_.max_concurrent_fetches), unique_ids.size());
        if (workers <= 1) {
            for (const auto& id : unique_ids) {
                vuln_details.emplace(id, fetch_vuln(id.as_str()));
            }
        } else {
            std::atomic<size_t> next_idx{0};
            std::mutex result_mutex;
            std::exception_ptr first_error;
            std::atomic<bool> has_error{false};
            std::vector<std::thread> threads;
            threads.reserve(workers);
            for (size_t w = 0; w < workers; ++w) {
                threads.emplace_back([&]() {
                    while (!has_error.load(std::memory_order_relaxed)) {
                        size_t idx =
                            next_idx.fetch_add(1, std::memory_order_relaxed);
                        if (idx >= unique_ids.size()) break;
                        try {
                            const auto& id = unique_ids[idx];
                            auto rec = fetch_vuln(id.as_str());
                            std::lock_guard<std::mutex> lock(result_mutex);
                            vuln_details.emplace(id, std::move(rec));
                        } catch (...) {
                            std::lock_guard<std::mutex> lock(result_mutex);
                            if (!first_error) {
                                first_error = std::current_exception();
                            }
                            has_error.store(true, std::memory_order_relaxed);
                            break;
                        }
                    }
                });
            }
            for (auto& t : threads) t.join();
            if (first_error) {
                std::rethrow_exception(first_error);
            }
        }
    }

    // Формируем находки в порядке зависимостей
    std::vector<Finding> findings;
    for (const auto& dep : dependencies) {
        auto it = dep_vuln_ids.find(dep);
        if (it == dep_vuln_ids.end() || it->second.empty()) continue;
        const auto& vuln_ids = it->second;

        std::vector<OsvVulnerabilityRecord> records;
        records.reserve(vuln_ids.size());
        for (const auto& id : vuln_ids) {
            auto vit = vuln_details.find(id);
            if (vit != vuln_details.end()) {
                records.push_back(vit->second);
            }
        }

        auto deduped = deduplicate_osv_records(records);
        for (auto& rec : deduped) {
            findings.push_back(
                vulnerability_to_finding(dep, std::move(rec), vuln_ids));
        }
    }

    return findings;
}

Finding OsvService::vulnerability_to_finding(
    const Dependency& dependency,
    OsvVulnerabilityRecord record,
    const std::unordered_set<VulnerabilityID>& advisory_ids) {
    return osv_record_to_finding(dependency, std::move(record), advisory_ids);
}

// ============================================================================
// ProjectStatusAudit (PEP 792)
// ============================================================================

std::optional<AdverseStatus> ProjectStatusAudit::to_adverse(
    std::string_view status) noexcept {
    if (status == "archived") return AdverseStatus::Archived;
    if (status == "quarantined") return AdverseStatus::Quarantined;
    if (status == "deprecated") return AdverseStatus::Deprecated;
    return std::nullopt;  // "active" или неизвестный статус
}

Findings ProjectStatusAudit::query_batch(
    const std::vector<PackageName>& projects) const {
    Findings out;
    if (!fetcher_) return out;
    for (const auto& name : projects) {
        try {
            auto status = fetcher_(name);
            if (status.has_value()) {
                out.add_project_status(std::move(*status));
            }
        } catch (...) {
            // Транзиентные ошибки пропускаем (паритет с upstream project_status.rs)
        }
    }
    return out;
}

} // namespace yv::audit
