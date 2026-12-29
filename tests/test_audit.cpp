// Модульные тесты для yv-audit (паритет с uv-audit 0.14.0 + расширения)
#include "yv/audit.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <httplib.h>
#include <nlohmann/json.hpp>

using namespace yv::audit;
using yv::DisplaySafeUrl;
using yv::PackageName;
using yv::Version;
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

int g_failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "] "     \
                      << #cond << std::endl;                                 \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

#define CHECK_EQ(a, b)                                                       \
    do {                                                                     \
        auto _va = (a);                                                      \
        auto _vb = (b);                                                      \
        if (!(_va == _vb)) {                                                 \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "] "     \
                      << #a << " == " << #b << std::endl;                    \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

// ============================================================================
// 1. Timestamp (RFC 3339)
// ============================================================================

void test_timestamp() {
    auto t1 = Timestamp::parse("2026-01-01T00:00:00Z");
    CHECK(t1.has_value());
    CHECK_EQ(t1->to_string(), "2026-01-01T00:00:00Z");

    auto t2 = Timestamp::parse("2026-01-01T02:00:00+02:00");
    CHECK(t2.has_value());
    CHECK(*t1 == *t2);

    auto t3 = Timestamp::parse("2026-01-01T00:00:00.123456Z");
    CHECK(t3.has_value());
    CHECK_EQ(t3->nanos, 123456000u);
    CHECK_EQ(t3->to_string(), "2026-01-01T00:00:00.123456Z");
    CHECK(*t1 < *t3);

    // Високосный день
    auto leap = Timestamp::parse("2024-02-29T12:34:56Z");
    CHECK(leap.has_value());
    CHECK_EQ(leap->to_string(), "2024-02-29T12:34:56Z");

    // Невалидные даты и строки
    CHECK(!Timestamp::parse("2025-02-29T00:00:00Z").has_value());
    CHECK(!Timestamp::parse("not-a-timestamp").has_value());
    CHECK(!Timestamp::parse("2026-01-01").has_value());
    CHECK(!Timestamp::parse("").has_value());

    std::cout << "  PASS: Timestamp\n";
}

// ============================================================================
// 2. VulnerabilityID, AdverseStatus, Dependency
// ============================================================================

void test_types_and_ids() {
    VulnerabilityID id1("  cve-2026-12345 ");
    CHECK_EQ(id1.as_str(), "CVE-2026-12345");
    CHECK(!id1.is_malware());

    VulnerabilityID id2("ghsa-abcd-efgh-ijkl");
    CHECK_EQ(id2.as_str(), "GHSA-abcd-efgh-ijkl");

    VulnerabilityID id3("pysec-2023-0001");
    CHECK_EQ(id3.as_str(), "PYSEC-2023-0001");

    VulnerabilityID mal("mal-2026-9999");
    CHECK_EQ(mal.as_str(), "MAL-2026-9999");
    CHECK(mal.is_malware());

    CHECK(id3.source_priority() < id2.source_priority());
    CHECK(id2.source_priority() < id1.source_priority());
    CHECK(id1.source_priority() < mal.source_priority());

    CHECK_EQ(to_str(AdverseStatus::Archived), "archived");
    CHECK_EQ(to_str(AdverseStatus::Quarantined), "quarantined");
    CHECK_EQ(to_str(AdverseStatus::Deprecated), "deprecated");

    auto dep = Dependency::parse("Package_A", "1.2.3");
    CHECK_EQ(dep.name().as_str(), "package-a");
    CHECK_EQ(dep.version().to_string(), "1.2.3");
    CHECK_EQ(dep.source(), DependencySource::Registry);
    CHECK_EQ(dep.name_version(), "package-a 1.2.3");

    auto dep_git = dep.with_source(DependencySource::Git);
    CHECK_EQ(dep_git.source(), DependencySource::Git);
    CHECK(dep_git.name() == dep.name());

    std::cout << "  PASS: VulnerabilityID, AdverseStatus, Dependency\n";
}

// ============================================================================
// 3. CVSS v3.1 и v4.0 разбор и оценка
// ============================================================================

void test_cvss() {
    CHECK(severity_from_score(0.0) == Severity::None);
    CHECK(severity_from_score(0.1) == Severity::Low);
    CHECK(severity_from_score(3.9) == Severity::Low);
    CHECK(severity_from_score(4.0) == Severity::Medium);
    CHECK(severity_from_score(6.9) == Severity::Medium);
    CHECK(severity_from_score(7.0) == Severity::High);
    CHECK(severity_from_score(8.9) == Severity::High);
    CHECK(severity_from_score(9.0) == Severity::Critical);
    CHECK(severity_from_score(10.0) == Severity::Critical);

    CHECK(parse_severity("CRITICAL") == Severity::Critical);
    CHECK(parse_severity("moderate") == Severity::Medium);
    CHECK(parse_severity("LOW") == Severity::Low);
    CHECK(!parse_severity("bogus").has_value());

    // CVSS v3.1: классический критический вектор -> 9.8
    auto v3_crit = parse_cvss("CVSS:3.1/AV:N/AC:L/PR:N/UI:N/S:U/C:H/I:H/A:H");
    CHECK(v3_crit.valid());
    CHECK_EQ(v3_crit.version.value_or(""), "3.1");
    CHECK(v3_crit.base_score.has_value());
    CHECK(std::fabs(*v3_crit.base_score - 9.8) < 1e-6);
    CHECK(v3_crit.base_severity == Severity::Critical);

    // CVSS v3.1: XSS со сменой области (S:C) -> 6.1 Medium
    auto v3_xss = parse_cvss("CVSS:3.1/AV:N/AC:L/PR:N/UI:R/S:C/C:L/I:L/A:N");
    CHECK(v3_xss.valid());
    CHECK(v3_xss.base_score.has_value());
    CHECK(std::fabs(*v3_xss.base_score - 6.1) < 1e-6);
    CHECK(v3_xss.base_severity == Severity::Medium);

    // CVSS v3.1: нулевое воздействие -> 0.0 None
    auto v3_zero = parse_cvss("CVSS:3.1/AV:N/AC:L/PR:N/UI:N/S:U/C:N/I:N/A:N");
    CHECK(v3_zero.valid());
    CHECK(v3_zero.base_score.has_value());
    CHECK(std::fabs(*v3_zero.base_score - 0.0) < 1e-6);
    CHECK(v3_zero.base_severity == Severity::None);

    // CVSS v4.0: максимальный вектор -> 10.0 Critical
    auto v4_max = parse_cvss(
        "CVSS:4.0/AV:N/AC:L/AT:N/PR:N/UI:N/VC:H/VI:H/VA:H/SC:H/SI:H/SA:H");
    CHECK(v4_max.valid());
    CHECK_EQ(v4_max.version.value_or(""), "4.0");
    CHECK(v4_max.base_score.has_value());
    CHECK(std::fabs(*v4_max.base_score - 10.0) < 1e-6);
    CHECK(v4_max.base_severity == Severity::Critical);

    // CVSS v4.0: нулевое воздействие -> 0.0 None
    auto v4_zero = parse_cvss(
        "CVSS:4.0/AV:N/AC:L/AT:N/PR:N/UI:N/VC:N/VI:N/VA:N/SC:N/SI:N/SA:N");
    CHECK(v4_zero.valid());
    CHECK(std::fabs(v4_zero.base_score.value_or(-1.0) - 0.0) < 1e-6);
    CHECK(v4_zero.base_severity == Severity::None);

    // CVSS v4.0: /E:U/ меняет EQ5=2 -> MacroVector "000120" = 9.1
    auto v4_eu = parse_cvss(
        "CVSS:4.0/AV:N/AC:L/AT:N/PR:N/UI:N/VC:H/VI:H/VA:H/SC:H/SI:H/SA:H/E:U");
    CHECK(v4_eu.valid());
    CHECK(std::fabs(v4_eu.base_score.value_or(-1.0) - 9.1) < 1e-6);

    std::cout << "  PASS: CVSS v3.1 & v4.0\n";
}

// ============================================================================
// 4. Vulnerability: normalize_summary, best_id, matches
// ============================================================================

void test_vulnerability_helpers() {
    auto norm = Vulnerability::normalize_summary("  Line 1\nLine 2  \n");
    CHECK(norm.has_value());
    CHECK_EQ(*norm, "Line 1Line 2");

    Vulnerability v;
    v.dependency = Dependency::parse("requests", "2.25.0");
    v.id = VulnerabilityID("OSV-2023-001");
    v.aliases = {VulnerabilityID("CVE-2023-0001"),
                 VulnerabilityID("GHSA-1111-2222-3333"),
                 VulnerabilityID("PYSEC-2023-0002")};

    // Приоритет: PYSEC > GHSA > CVE
    CHECK_EQ(v.best_id().as_str(), "PYSEC-2023-0002");
    CHECK(v.matches(VulnerabilityID("CVE-2023-0001")));
    CHECK(v.matches("OSV-2023-001"));
    CHECK(!v.matches("CVE-9999-9999"));

    std::cout << "  PASS: Vulnerability helpers\n";
}

// ============================================================================
// 5. OSV JSON парсинг (batch + detail)
// ============================================================================

void test_osv_json_parsing() {
    // Querybatch ответ
    const std::string batch_json = R"({
        "results": [
            {"vulns": [{"id": "VULN-1", "modified": "2026-01-01T00:00:00Z"},
                       {"id": "VULN-3", "modified": "2026-01-03T00:00:00Z"}]},
            {"vulns": [{"id": "VULN-2", "modified": "2026-01-02T00:00:00Z"}],
             "next_page_token": "page2"}
        ]
    })";
    auto batch = parse_osv_query_batch_json(batch_json);
    CHECK(batch.has_value());
    CHECK_EQ(batch->size(), 2u);
    CHECK_EQ((*batch)[0].vuln_ids.size(), 2u);
    CHECK_EQ((*batch)[0].vuln_ids[0], "VULN-1");
    CHECK(!(*batch)[0].next_page_token.has_value());
    CHECK_EQ((*batch)[1].vuln_ids[0], "VULN-2");
    CHECK((*batch)[1].next_page_token == "page2");

    // Невалидный JSON
    CHECK(!parse_osv_query_batch_json("{bad json").has_value());
    CHECK(!parse_osv_query_batch_json("{}").has_value());

    // Детальная OSV-запись
    const std::string detail_json = R"({
        "schema_version": "1.6.0",
        "id": "GHSA-aaaa-bbbb-cccc",
        "modified": "2026-01-02T00:00:00Z",
        "published": "2026-01-01T00:00:00Z",
        "withdrawn": "2026-02-01T00:00:00Z",
        "summary": "  Vulnerable package\nsummary  ",
        "details": "Full description text",
        "aliases": ["CVE-2026-0001", "PYSEC-2026-2"],
        "severity": [
            {"type": "CVSS_V3", "score": "CVSS:3.1/AV:N/AC:L/PR:N/UI:N/S:U/C:H/I:H/A:H"}
        ],
        "affected": [
            {
                "package": {"name": "Package_A", "ecosystem": "PyPI"},
                "ranges": [
                    {
                        "type": "ECOSYSTEM",
                        "events": [
                            {"introduced": "0"},
                            {"fixed": "1.0.5"},
                            {"fixed": "2.0.1"}
                        ]
                    },
                    {
                        "type": "SEMVER",
                        "events": [{"fixed": "9.9.9"}]
                    }
                ]
            },
            {
                "package": {"name": "other-pkg", "ecosystem": "PyPI"},
                "ranges": [
                    {
                        "type": "ECOSYSTEM",
                        "events": [{"fixed": "3.0.0"}]
                    }
                ]
            }
        ],
        "references": [
            {"type": "WEB", "url": "https://example.com/web"},
            {"type": "ADVISORY", "url": "https://github.com/advisories/GHSA-aaaa-bbbb-cccc"}
        ]
    })";
    auto rec = parse_osv_vulnerability_json(detail_json);
    CHECK(rec.has_value());
    CHECK_EQ(rec->id, "GHSA-aaaa-bbbb-cccc");
    CHECK_EQ(rec->modified.to_string(), "2026-01-02T00:00:00Z");
    CHECK(rec->published.has_value());
    CHECK(rec->withdrawn.has_value());
    CHECK(rec->cvss.has_value());
    CHECK(std::fabs(rec->cvss->base_score.value_or(-1.0) - 9.8) < 1e-6);

    // Проверка преобразования в Finding: ссылка (ADVISORY приоритетнее WEB) + fix_versions
    Dependency dep = Dependency::parse("package-a", "1.0.0");
    std::unordered_set<VulnerabilityID> advisory_ids;
    auto finding = osv_record_to_finding(dep, *rec, advisory_ids);
    CHECK(finding.is_vulnerability());
    const auto& v = finding.as_vulnerability();
    CHECK_EQ(v.dependency.name().as_str(), "package-a");
    // Первичный ID GHSA-..., а PYSEC-2026-2 не в advisory_ids -> остаётся GHSA-...
    CHECK_EQ(v.id.as_str(), "GHSA-aaaa-bbbb-cccc");
    CHECK(v.link.has_value());
    CHECK_EQ(v.link->as_str(),
             "https://github.com/advisories/GHSA-aaaa-bbbb-cccc");
    // Только ECOSYSTEM-диапазоны для package-a: 1.0.5 и 2.0.1
    CHECK_EQ(v.fix_versions.size(), 2u);
    CHECK_EQ(v.fix_versions[0].to_string(), "1.0.5");
    CHECK_EQ(v.fix_versions[1].to_string(), "2.0.1");
    CHECK_EQ(*v.summary, "Vulnerable packagesummary");
    // Проверка нормализованного summary без \n
    CHECK(v.summary->find('\n') == std::string::npos);
    // best_id выбирает PYSEC-2026-2 из алиасов
    CHECK_EQ(v.best_id().as_str(), "PYSEC-2026-2");
    // Поля обратной совместимости
    CHECK_EQ(v.package, "package-a");
    CHECK_EQ(v.version, "1.0.0");
    CHECK_EQ(v.fix_version, "2.0.1");

    // Проверка смены первичного ID, когда меньший алиас есть в advisory_ids
    std::unordered_set<VulnerabilityID> adv_with_pysec;
    adv_with_pysec.insert(VulnerabilityID("PYSEC-2026-2"));
    auto finding2 = osv_record_to_finding(dep, *rec, adv_with_pysec);
    CHECK_EQ(finding2.as_vulnerability().id.as_str(), "PYSEC-2026-2");

    // Синтез ссылки osv.dev при отсутствии references
    auto no_refs = parse_osv_vulnerability_json(
        R"({"id": "OSV-1", "modified": "2026-01-01T00:00:00Z"})");
    CHECK(no_refs.has_value());
    auto f3 = osv_record_to_finding(dep, *no_refs, {});
    CHECK(f3.as_vulnerability().link.has_value());
    CHECK_EQ(f3.as_vulnerability().link->as_str(),
             "https://osv.dev/vulnerability/OSV-1");

    // Невалидная запись
    CHECK(!parse_osv_vulnerability_json("{\"id\":\"X\"}").has_value());
    CHECK(!parse_osv_vulnerability_json("not json").has_value());

    std::cout << "  PASS: OSV JSON parsing & record conversion\n";
}

// ============================================================================
// 6. Дедупликация с транзитивными алиасами (паритет с test_deduplicate_transitive_aliases)
// ============================================================================

void test_deduplicate_transitive_aliases() {
    auto make_vuln = [](std::string id, std::vector<std::string> aliases,
                        std::string modified_ts) {
        auto ts = Timestamp::parse(modified_ts);
        CHECK(ts.has_value());
        Vulnerability v;
        v.dependency = Dependency::parse("demo", "1.0.0");
        v.id = VulnerabilityID(id);
        for (auto& a : aliases) v.aliases.emplace_back(a);
        v.modified = *ts;
        return v;
    };

    std::vector<Vulnerability> records = {
        make_vuln("PYSEC-B", {"CVE-1"}, "2026-01-02T00:00:00Z"),
        make_vuln("GHSA-B", {}, "2026-01-03T00:00:00Z"),
        make_vuln("PYSEC-A", {"CVE-2"}, "2026-01-02T00:00:00Z"),
        make_vuln("GHSA-A", {"CVE-1", "CVE-2"}, "2026-01-01T00:00:00Z"),
    };

    auto deduped = deduplicate_vulnerabilities(records);
    CHECK_EQ(deduped.size(), 2u);
    CHECK_EQ(deduped[0].id.as_str(), "PYSEC-A");
    CHECK_EQ(deduped[0].aliases.size(), 4u);
    CHECK_EQ(deduped[0].aliases[0].as_str(), "CVE-1");
    CHECK_EQ(deduped[0].aliases[1].as_str(), "CVE-2");
    CHECK_EQ(deduped[0].aliases[2].as_str(), "GHSA-A");
    CHECK_EQ(deduped[0].aliases[3].as_str(), "PYSEC-B");

    CHECK_EQ(deduped[1].id.as_str(), "GHSA-B");
    CHECK(deduped[1].aliases.empty());

    std::cout << "  PASS: deduplicate_vulnerabilities (transitive aliases)\n";
}

// ============================================================================
// 7. IgnoreRule, Findings, сортировка
// ============================================================================

void test_ignore_rules_and_findings() {
    auto future_date = IgnoreDate::parse("2099-12-31");
    auto past_date = IgnoreDate::parse("2020-01-01");
    CHECK(future_date.has_value());
    CHECK(past_date.has_value());
    CHECK(!IgnoreDate::parse("2026-13-01").has_value());
    CHECK(!IgnoreDate::parse("bad").has_value());

    // Разбор строковой спецификации
    auto r1 = IgnoreRule::parse("CVE-2026-1234@2099-12-31");
    CHECK_EQ(r1.vulnerability_id().as_str(), "CVE-2026-1234");
    CHECK(r1.until.has_value());
    CHECK(!r1.ignore_unfixed);

    auto r2 = IgnoreRule::parse("CVE-2026-5678;unfixed");
    CHECK_EQ(r2.vulnerability_id().as_str(), "CVE-2026-5678");
    CHECK(!r2.until.has_value());
    CHECK(r2.ignore_unfixed);

    auto now = Timestamp::now();

    Vulnerability v_fixed;
    v_fixed.dependency = Dependency::parse("pkg", "1.0.0");
    v_fixed.id = VulnerabilityID("GHSA-0001-0002-0003");
    v_fixed.aliases = {VulnerabilityID("CVE-2026-1234")};
    v_fixed.fix_versions = {Version::parse("1.0.1")};

    Vulnerability v_unfixed;
    v_unfixed.dependency = Dependency::parse("pkg", "2.0.0");
    v_unfixed.id = VulnerabilityID("CVE-2026-5678");

    // Совпадение по алиасу + активная дата
    auto r_future = IgnoreRule::by_id(VulnerabilityID("CVE-2026-1234"), future_date);
    CHECK(r_future.matches(v_fixed, now));

    // Истекшая дата не подавляет
    auto r_expired = IgnoreRule::by_id(VulnerabilityID("CVE-2026-1234"), past_date);
    CHECK(!r_expired.matches(v_fixed, now));

    // unfixed не подавляет исправленную уязвимость, но подавляет неисправленную
    auto r_unfixed = IgnoreRule::unfixed(VulnerabilityID("CVE-2026-1234"));
    CHECK(!r_unfixed.matches(v_fixed, now));
    auto r_unfixed2 = IgnoreRule::unfixed(VulnerabilityID("CVE-2026-5678"));
    CHECK(r_unfixed2.matches(v_unfixed, now));

    // Findings::apply_ignores и сортировка
    Findings findings;
    findings.add_vulnerability(v_unfixed);
    ProjectStatus ps;
    ps.name = PackageName::parse("old-pkg");
    ps.status = AdverseStatus::Archived;
    ps.reason = "No longer maintained";
    findings.add_project_status(ps);
    findings.add_vulnerability(v_fixed);

    findings.sort();
    CHECK_EQ(findings.size(), 3u);
    CHECK_EQ(findings.items()[0].as_vulnerability().id.as_str(), "GHSA-0001-0002-0003");
    CHECK_EQ(findings.items()[1].as_vulnerability().id.as_str(), "CVE-2026-5678");
    CHECK(findings.items()[2].is_project_status());

    std::unordered_set<VulnerabilityID> matched;
    std::vector<IgnoreRule> rules = {
        IgnoreRule::by_id(VulnerabilityID("CVE-2026-1234")),
        IgnoreRule::unfixed(VulnerabilityID("CVE-2026-5678")),
        IgnoreRule::by_id(VulnerabilityID("CVE-9999-0000")),  // не совпадёт
    };
    auto filtered = findings.apply_ignores(rules, matched);
    CHECK_EQ(filtered.vulnerability_count(), 0u);
    CHECK_EQ(filtered.project_status_count(), 1u);
    CHECK_EQ(matched.size(), 2u);
    CHECK(matched.contains(VulnerabilityID("CVE-2026-1234")));
    CHECK(matched.contains(VulnerabilityID("CVE-2026-5678")));

    std::cout << "  PASS: IgnoreRule, Findings sorting & filtering\n";
}

// ============================================================================
// 8. AuditReport рендеринг (text, JSON, SARIF)
// ============================================================================

void test_report_rendering() {
    AuditReport report;
    report.n_packages = 2;
    report.artifact_uri = "uv.lock";

    Vulnerability v;
    v.dependency = Dependency::parse("requests", "2.25.0");
    v.id = VulnerabilityID("PYSEC-2023-0001");
    v.aliases = {VulnerabilityID("CVE-2023-0001")};
    v.summary = "Header injection vulnerability";
    v.description = "Detailed text";
    v.link = DisplaySafeUrl::parse_relaxed("https://osv.dev/vulnerability/PYSEC-2023-0001");
    v.fix_versions = {Version::parse("2.31.0")};
    v.published = Timestamp::parse("2023-05-22T00:00:00Z");
    v.modified = Timestamp::parse("2023-05-23T00:00:00Z");
    v.cvss = parse_cvss("CVSS:3.1/AV:N/AC:L/PR:N/UI:N/S:U/C:H/I:H/A:H");
    v.compute_severity();
    v.sync_compat_fields();
    report.findings.add_vulnerability(v);

    ProjectStatus ps;
    ps.name = PackageName::parse("legacy-lib");
    ps.status = AdverseStatus::Deprecated;
    ps.reason = "Use modern-lib instead";
    report.findings.add_project_status(ps);

    CHECK(report.failed());
    CHECK_EQ(report.exit_code(), 1u);

    // Текстовый рендеринг (без ANSI)
    const std::string text = report.render_text(false);
    CHECK(text.find("Found 1 known vulnerability and 1 adverse project status in 2 packages") != std::string::npos);
    CHECK(text.find("Vulnerabilities:") != std::string::npos);
    CHECK(text.find("requests 2.25.0 has 1 known vulnerability:") != std::string::npos);
    CHECK(text.find("- PYSEC-2023-0001: Header injection vulnerability") != std::string::npos);
    CHECK(text.find("Fixed in: 2.31.0") != std::string::npos);
    CHECK(text.find("Advisory information: https://osv.dev/vulnerability/PYSEC-2023-0001") != std::string::npos);
    CHECK(text.find("Adverse statuses:") != std::string::npos);
    CHECK(text.find("- legacy-lib is deprecated: Use modern-lib instead") != std::string::npos);

    // JSON рендеринг
    const std::string json_str = report.render_json();
    json parsed = json::parse(json_str);
    CHECK_EQ(parsed["schema"]["version"].get<std::string>(), "preview");
    CHECK_EQ(parsed["summary"]["audited_packages"].get<std::size_t>(), 2u);
    CHECK_EQ(parsed["summary"]["vulnerabilities"].get<std::size_t>(), 1u);
    CHECK_EQ(parsed["summary"]["adverse_statuses"].get<std::size_t>(), 1u);
    CHECK_EQ(parsed["vulnerabilities"][0]["id"].get<std::string>(), "PYSEC-2023-0001");
    CHECK_EQ(parsed["vulnerabilities"][0]["display_id"].get<std::string>(), "PYSEC-2023-0001");
    CHECK_EQ(parsed["vulnerabilities"][0]["fix_versions"][0].get<std::string>(), "2.31.0");
    CHECK_EQ(parsed["vulnerabilities"][0]["severity"].get<std::string>(), "critical");
    CHECK_EQ(parsed["adverse_statuses"][0]["name"].get<std::string>(), "legacy-lib");
    CHECK_EQ(parsed["adverse_statuses"][0]["status"].get<std::string>(), "deprecated");

    // SARIF рендеринг
    const std::string sarif_str = report.render_sarif();
    json sarif = json::parse(sarif_str);
    CHECK_EQ(sarif["version"].get<std::string>(), "2.1.0");
    CHECK_EQ(sarif["runs"][0]["results"][0]["ruleId"].get<std::string>(), "PYSEC-2023-0001");
    CHECK_EQ(sarif["runs"][0]["results"][0]["level"].get<std::string>(), "error");

    std::cout << "  PASS: AuditReport (text, JSON, SARIF)\n";
}

// ============================================================================
// 9. Живой HTTP round-trip с in-process httplib::Server (mock OSV)
// ============================================================================

void test_live_osv_server() {
    httplib::Server server;

    std::mutex req_mutex;
    std::vector<json> batch_requests;
    std::vector<std::string> detail_paths;
    std::atomic<int> flaky_counter{0};

    // Эндпоинт /v1/querybatch
    server.Post("/v1/querybatch", [&](const httplib::Request& req,
                                      httplib::Response& res) {
        json body = json::parse(req.body);
        {
            std::lock_guard<std::mutex> lock(req_mutex);
            batch_requests.push_back(body);
        }
        json results = json::array();
        for (const auto& q : body["queries"]) {
            std::string pkg = q["package"]["name"].get<std::string>();
            bool has_token = q.contains("page_token");
            if (pkg == "package-a" && !has_token) {
                results.push_back({
                    {"vulns",
                     json::array({{{"id", "VULN-1"}, {"modified", "2026-01-01T00:00:00Z"}},
                                  {{"id", "VULN-3"}, {"modified", "2026-01-03T00:00:00Z"}}})},
                    {"next_page_token", "tok1"},
                });
            } else if (pkg == "package-a" && has_token) {
                results.push_back({
                    {"vulns",
                     json::array({{{"id", "VULN-4"}, {"modified", "2026-01-04T00:00:00Z"}}})},
                });
            } else if (pkg == "package-b") {
                results.push_back({
                    {"vulns",
                     json::array({{{"id", "VULN-2"}, {"modified", "2026-01-02T00:00:00Z"}},
                                  {{"id", "MAL-2026-0001"}, {"modified", "2026-01-02T00:00:00Z"}}})},
                });
            } else if (pkg == "flaky-pkg") {
                // Имитируем временную ошибку 500 на первом запросе
                if (flaky_counter.fetch_add(1) == 0) {
                    res.status = 500;
                    res.set_content("temporary error", "text/plain");
                    return;
                }
                results.push_back({
                    {"vulns",
                     json::array({{{"id", "VULN-1"}, {"modified", "2026-01-01T00:00:00Z"}}})},
                });
            } else {
                // Для батч-теста (package-0 .. package-1000) отдаём пустые результаты
                results.push_back({{"vulns", json::array()}});
            }
        }
        res.set_content(json({{"results", results}}).dump(), "application/json");
    });

    // Эндпоинт /v1/vulns/:id
    server.Get(R"(/v1/vulns/(.+))", [&](const httplib::Request& req,
                                        httplib::Response& res) {
        std::string id = req.matches[1].str();
        {
            std::lock_guard<std::mutex> lock(req_mutex);
            detail_paths.push_back(id);
        }
        if (id == "VULN-1") {
            res.set_content(
                R"({
                    "id": "VULN-1",
                    "modified": "2026-01-01T00:00:00Z",
                    "aliases": ["CVE-2026-1001"],
                    "summary": "Remote code execution in package-a",
                    "details": "Detailed advisory",
                    "affected": [{
                        "package": {"name": "package-a", "ecosystem": "PyPI"},
                        "ranges": [{
                            "type": "ECOSYSTEM",
                            "events": [{"introduced": "0"}, {"fixed": "1.2.0"}]
                        }]
                    }],
                    "references": [{"type": "ADVISORY", "url": "https://example.org/adv/VULN-1"}]
                })",
                "application/json");
        } else if (id == "VULN-2" || id == "VULN-3" || id == "VULN-4" ||
                   id == "MAL-2026-0001") {
            json v = {{"id", id}, {"modified", "2026-01-02T00:00:00Z"}};
            res.set_content(v.dump(), "application/json");
        } else {
            res.status = 404;
            res.set_content("not found", "text/plain");
        }
    });

    int port = server.bind_to_any_port("127.0.0.1");
    CHECK(port > 0);
    std::thread server_thread([&]() { server.listen_after_bind(); });
    // Дадим серверу время на инициализацию
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    const std::string base_url = "http://127.0.0.1:" + std::to_string(port);

    // 9.1 query_identifiers с пагинацией + query_batch с детальными запросами
    {
        auto temp_cache = yv::cache::Cache::temp();
        OsvClientOptions opts;
        opts.base_url = base_url;
        opts.max_retries = 2;
        opts.use_cache = true;

        OsvService svc(std::move(temp_cache), opts);
        std::vector<Dependency> deps = {
            Dependency::parse("package-a", "1.0.0"),
            Dependency::parse("package-b", "2.0.0"),
        };

        auto findings = svc.query_batch(deps, OsvFilter::All);
        // package-a: VULN-1 (стр. 1) + VULN-3 (стр. 1) + VULN-4 (стр. 2) = 3
        // package-b: VULN-2 + MAL-2026-0001 = 2
        CHECK_EQ(findings.size(), 5u);

        bool found_v1 = false;
        for (const auto& f : findings) {
            if (f.is_vulnerability() && f.as_vulnerability().id.as_str() == "VULN-1") {
                found_v1 = true;
                const auto& v = f.as_vulnerability();
                CHECK_EQ(v.dependency.name().as_str(), "package-a");
                CHECK_EQ(v.fix_versions.size(), 1u);
                CHECK_EQ(v.fix_versions[0].to_string(), "1.2.0");
                CHECK(v.link.has_value());
                CHECK_EQ(v.link->as_str(), "https://example.org/adv/VULN-1");
                // GHSA/CVE приоритет: CVE-2026-1001 в алиасах -> best_id = CVE-2026-1001
                CHECK_EQ(v.best_id().as_str(), "CVE-2026-1001");
            }
        }
        CHECK(found_v1);

        // Проверяем, что пагинация отправила 2 запроса querybatch
        {
            std::lock_guard<std::mutex> lock(req_mutex);
            CHECK_EQ(batch_requests.size(), 2u);
            CHECK_EQ(batch_requests[0]["queries"].size(), 2u);
            CHECK_EQ(batch_requests[1]["queries"].size(), 1u);
            CHECK_EQ(batch_requests[1]["queries"][0]["page_token"].get<std::string>(), "tok1");
        }

        // 9.2 Фильтр Malware: должны остаться только MAL-уязвимости
        batch_requests.clear();
        detail_paths.clear();
        auto findings_mal = svc.query_batch(deps, OsvFilter::Malware);
        CHECK_EQ(findings_mal.size(), 1u);
        CHECK_EQ(findings_mal[0].as_vulnerability().id.as_str(), "MAL-2026-0001");

        // 9.3 Offline-режим читает из CacheBucket::Osv без сетевых запросов
        OsvClientOptions online_opts;
        online_opts.base_url = base_url;
        online_opts.use_cache = true;
        auto durable_root = fs::temp_directory_path() / "yv_audit_test_cache";
        fs::remove_all(durable_root);
        {
            yv::cache::Cache c(durable_root);
            OsvService online(std::move(c), online_opts);
            auto r = online.query_batch({Dependency::parse("package-a", "1.0.0")});
            CHECK_EQ(r.size(), 3u);
        }
        {
            yv::cache::Cache c(durable_root);
            OsvClientOptions offline_opts;
            offline_opts.base_url = "http://127.0.0.1:1";  // недоступный порт
            offline_opts.offline = true;
            offline_opts.use_cache = true;
            OsvService offline(std::move(c), offline_opts);
            auto r = offline.query_batch({Dependency::parse("package-a", "1.0.0")});
            CHECK_EQ(r.size(), 3u);
            bool has_vuln1 = false;
            for (const auto& f : r) {
                if (f.is_vulnerability() && f.as_vulnerability().id.as_str() == "VULN-1") {
                    has_vuln1 = true;
                }
            }
            CHECK(has_vuln1);

            // Кэш-промах в offline-режиме должен бросить OfflineCacheMiss
            bool threw_offline = false;
            try {
                offline.query_batch({Dependency::parse("never-cached-pkg", "9.9.9")});
            } catch (const OsvError& e) {
                threw_offline = (e.kind() == OsvError::Kind::OfflineCacheMiss);
            }
            CHECK(threw_offline);
        }
        fs::remove_all(durable_root);

        // 9.4 Retry на временную HTTP 500 ошибку
        auto flaky_cache = yv::cache::Cache::temp();
        OsvService flaky_svc(std::move(flaky_cache), opts);
        auto flaky_findings =
            flaky_svc.query_batch({Dependency::parse("flaky-pkg", "1.0.0")});
        CHECK_EQ(flaky_findings.size(), 1u);
        CHECK_EQ(flaky_findings[0].as_vulnerability().id.as_str(), "VULN-1");

        // 9.5 Разбиение батча > 1000 (паритет с test_query_identifiers_batch_limit)
        // Используем отдельный быстрый транспорт для 1001 пакета без 1001 HTTP-запросов
        std::vector<size_t> batch_sizes_seen;
        std::mutex bs_mutex;
        auto fake_transport = [&](const std::string& /*method*/,
                                  const std::string& /*url*/,
                                  const std::optional<std::string>& req_body,
                                  std::vector<std::string>& /*headers*/) {
            json body = json::parse(*req_body);
            const auto& queries = body["queries"];
            {
                std::lock_guard<std::mutex> lock(bs_mutex);
                batch_sizes_seen.push_back(queries.size());
            }
            json results = json::array();
            for (const auto& q : queries) {
                if (q.contains("page_token")) {
                    results.push_back({{"vulns", json::array()}});
                } else {
                    results.push_back(
                        {{"vulns", json::array()}, {"next_page_token", "next"}});
                }
            }
            return json({{"results", results}}).dump();
        };

        auto batch_cache = yv::cache::Cache::temp();
        OsvService batch_svc(std::move(batch_cache), opts, fake_transport);
        std::vector<Dependency> many_deps;
        many_deps.reserve(OSV_QUERY_BATCH_SIZE + 1);
        for (size_t i = 0; i <= OSV_QUERY_BATCH_SIZE; ++i) {
            many_deps.push_back(
                Dependency::parse("package-" + std::to_string(i), "1.0.0"));
        }
        auto ids_map = batch_svc.query_identifiers(many_deps, OsvFilter::All);
        CHECK_EQ(ids_map.size(), many_deps.size());
        std::sort(batch_sizes_seen.begin(), batch_sizes_seen.end());
        CHECK_EQ(batch_sizes_seen.size(), 4u);
        if (batch_sizes_seen.size() == 4u) {
            CHECK_EQ(batch_sizes_seen[0], 1u);
            CHECK_EQ(batch_sizes_seen[1], 1u);
            CHECK_EQ(batch_sizes_seen[2], OSV_QUERY_BATCH_SIZE);
            CHECK_EQ(batch_sizes_seen[3], OSV_QUERY_BATCH_SIZE);
        }
    }

    server.stop();
    if (server_thread.joinable()) server_thread.join();

    std::cout << "  PASS: Live HTTP round-trip with mock OSV server\n";
}

} // namespace

int main() {
    std::cout << "Running yv-audit tests..." << std::endl;
    test_timestamp();
    test_types_and_ids();
    test_cvss();
    test_vulnerability_helpers();
    test_osv_json_parsing();
    test_deduplicate_transitive_aliases();
    test_ignore_rules_and_findings();
    test_report_rendering();
    test_live_osv_server();

    if (g_failures > 0) {
        std::cerr << "FAILED with " << g_failures << " failure(s)." << std::endl;
        return 1;
    }
    std::cout << "ALL yv-audit tests passed!" << std::endl;
    return 0;
}
