// yv-audit: рендеринг отчётов аудита (Text, JSON, SARIF 2.1.0)
#include "yv/audit.hpp"

#include <algorithm>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace yv::audit {

namespace {

using json = nlohmann::json;

// Вспомогательные обёртки ANSI-цветов
std::string bold(std::string_view s, bool color) {
    if (!color) return std::string(s);
    return "\x1b[1m" + std::string(s) + "\x1b[0m";
}

std::string yellow(std::string_view s, bool color) {
    if (!color) return std::string(s);
    return "\x1b[33m" + std::string(s) + "\x1b[0m";
}

std::string blue(std::string_view s, bool color) {
    if (!color) return std::string(s);
    return "\x1b[34m" + std::string(s) + "\x1b[0m";
}

std::string red(std::string_view s, bool color) {
    if (!color) return std::string(s);
    return "\x1b[31m" + std::string(s) + "\x1b[0m";
}

} // namespace

std::string AuditReport::render_text(bool use_color) const {
    const auto vulns = findings.vulnerabilities();
    const auto statuses = findings.project_statuses();

    std::ostringstream out;

    // 1. Заголовочная строка сводки
    std::string vuln_banner;
    if (!vulns.empty()) {
        std::string raw = std::to_string(vulns.size()) + " known vulnerabilit" +
                          (vulns.size() == 1 ? "y" : "ies");
        vuln_banner = yellow(raw, use_color);
    } else {
        vuln_banner = bold("no known vulnerabilities", use_color);
    }

    std::string status_banner;
    if (!statuses.empty()) {
        std::string raw = yellow(std::to_string(statuses.size()), use_color) +
                          " adverse project status" +
                          (statuses.size() == 1 ? "" : "es");
        status_banner = std::move(raw);
    } else {
        status_banner = bold("no adverse project statuses", use_color);
    }

    std::string pkg_label =
        std::to_string(n_packages) + " " +
        (n_packages == 1 ? "package" : "packages");
    out << "Found " << vuln_banner << " and " << status_banner << " in "
        << bold(pkg_label, use_color) << "\n";

    // 2. Секция уязвимостей (группировка по (имя, версия) зависимости)
    if (!vulns.empty()) {
        out << "\nVulnerabilities:\n\n";

        size_t i = 0;
        while (i < vulns.size()) {
            const auto& dep_key = vulns[i]->dependency;
            size_t j = i + 1;
            while (j < vulns.size() &&
                   vulns[j]->dependency == dep_key) {
                ++j;
            }
            const size_t count = j - i;
            std::string name_ver =
                dep_key.name().as_str() + " " + dep_key.version().to_string();
            out << bold(name_ver, use_color) << " has " << count
                << " known vulnerabilit" << (count == 1 ? "y" : "ies")
                << ":\n\n";

            for (size_t k = i; k < j; ++k) {
                const auto& v = *vulns[k];
                const std::string display_id = v.best_id().as_str();
                const std::string summary =
                    v.summary.has_value() && !v.summary->empty()
                        ? *v.summary
                        : "No summary provided";
                out << "- " << bold(display_id, use_color) << ": " << summary
                    << "\n";

                if (v.fix_versions.empty()) {
                    out << "\n  No fix versions available\n\n";
                } else {
                    std::string fixes;
                    for (size_t fi = 0; fi < v.fix_versions.size(); ++fi) {
                        if (fi > 0) fixes += ", ";
                        fixes += v.fix_versions[fi].to_string();
                    }
                    out << "\n  Fixed in: " << blue(fixes, use_color) << "\n\n";
                }

                if (v.link.has_value()) {
                    out << "  Advisory information: "
                        << blue(v.link->as_str(), use_color) << "\n\n";
                }
            }
            i = j;
        }
    }

    // 3. Секция неблагоприятных статусов проектов
    if (!statuses.empty()) {
        out << "\nAdverse statuses:\n\n";
        for (const auto* st : statuses) {
            const std::string status_str(to_str(st->status));
            std::string label = (st->status == AdverseStatus::Quarantined)
                                    ? red(status_str, use_color)
                                    : yellow(status_str, use_color);
            out << "- " << bold(st->name.as_str(), use_color) << " is " << label;
            if (st->reason.has_value() && !st->reason->empty()) {
                out << ": " << *st->reason;
            }
            out << "\n";
        }
    }

    return out.str();
}

std::string AuditReport::render_json() const {
    const auto vulns_raw = findings.vulnerabilities();
    const auto statuses_raw = findings.project_statuses();

    // Копируем указатели для детерминированной сортировки согласно json.rs
    std::vector<const Vulnerability*> vulns = vulns_raw;
    std::sort(vulns.begin(), vulns.end(),
              [](const Vulnerability* a, const Vulnerability* b) {
                  if (auto c = a->dependency.name() <=> b->dependency.name();
                      c != 0) {
                      return c < 0;
                  }
                  if (auto c = a->dependency.version() <=> b->dependency.version();
                      c != 0) {
                      return c < 0;
                  }
                  return a->best_id() < b->best_id();
              });

    std::vector<const ProjectStatus*> statuses = statuses_raw;
    std::sort(statuses.begin(), statuses.end(),
              [](const ProjectStatus* a, const ProjectStatus* b) {
                  if (auto c = a->name <=> b->name; c != 0) {
                      return c < 0;
                  }
                  return static_cast<uint8_t>(a->status) <
                         static_cast<uint8_t>(b->status);
              });

    json vulns_arr = json::array();
    for (const auto* v : vulns) {
        json aliases = json::array();
        for (const auto& a : v->aliases) {
            aliases.push_back(a.as_str());
        }
        json fixes = json::array();
        for (const auto& fv : v->fix_versions) {
            fixes.push_back(fv.to_string());
        }

        json item = {
            {"dependency",
             {{"name", v->dependency.name().as_str()},
              {"version", v->dependency.version().to_string()}}},
            {"id", v->id.as_str()},
            {"display_id", v->best_id().as_str()},
            {"aliases", std::move(aliases)},
            {"summary",
             v->summary.has_value() ? json(*v->summary) : json(nullptr)},
            {"description",
             v->description.has_value() ? json(*v->description) : json(nullptr)},
            {"link",
             v->link.has_value() ? json(v->link->as_str()) : json(nullptr)},
            {"fix_versions", std::move(fixes)},
            {"published",
             v->published.has_value() ? json(v->published->to_string())
                                      : json(nullptr)},
            {"modified",
             v->modified.has_value() ? json(v->modified->to_string())
                                     : json(nullptr)},
            {"severity",
             v->severity.has_value()
                 ? json(std::string(to_str(*v->severity)))
                 : json(nullptr)},
            {"cvss",
             v->cvss.has_value()
                 ? json({{"vector", v->cvss->vector},
                         {"version", v->cvss->version.value_or("")},
                         {"severity_type",
                          v->cvss->severity_type.value_or("")},
                         {"base_score", v->cvss->base_score.value_or(0.0)},
                         {"severity",
                          v->cvss->base_severity.has_value()
                              ? std::string(to_str(*v->cvss->base_severity))
                              : std::string("none")}})
                 : json(nullptr)},
        };
        vulns_arr.push_back(std::move(item));
    }

    json statuses_arr = json::array();
    for (const auto* s : statuses) {
        json item = {
            {"name", s->name.as_str()},
            {"status", std::string(to_str(s->status))},
            {"reason",
             s->reason.has_value() ? json(*s->reason) : json(nullptr)},
        };
        statuses_arr.push_back(std::move(item));
    }

    json report = {
        {"schema", {{"version", "preview"}}},
        {"summary",
         {{"audited_packages", n_packages},
          {"vulnerabilities", vulns_arr.size()},
          {"adverse_statuses", statuses_arr.size()}}},
        {"vulnerabilities", std::move(vulns_arr)},
        {"adverse_statuses", std::move(statuses_arr)},
    };

    return report.dump(2);
}

std::string AuditReport::render_sarif() const {
    const auto vulns = findings.vulnerabilities();

    json rules = json::array();
    json results = json::array();

    for (const auto* v : vulns) {
        const std::string rule_id = v->best_id().as_str();
        const std::string summary =
            v->summary.has_value() && !v->summary->empty()
                ? *v->summary
                : (v->description.has_value() ? *v->description : rule_id);

        std::string level = "warning";
        std::string sec_severity = "5.0";
        if (v->cvss.has_value()) {
            if (v->cvss->base_severity.has_value()) {
                switch (*v->cvss->base_severity) {
                    case Severity::Critical:
                        level = "error";
                        sec_severity = "9.0";
                        break;
                    case Severity::High:
                        level = "error";
                        sec_severity = "7.5";
                        break;
                    case Severity::Medium:
                        level = "warning";
                        sec_severity = "5.0";
                        break;
                    case Severity::Low:
                        level = "note";
                        sec_severity = "2.5";
                        break;
                    case Severity::None:
                        level = "note";
                        sec_severity = "0.0";
                        break;
                }
            }
            if (v->cvss->base_score.has_value()) {
                std::ostringstream ss;
                ss << (*v->cvss->base_score);
                sec_severity = ss.str();
            }
        }

        json rule = {
            {"id", rule_id},
            {"shortDescription", {{"text", summary}}},
            {"properties",
             {{"tags", json::array({"security", "vulnerability"})},
              {"security-severity", sec_severity}}},
        };
        rules.push_back(std::move(rule));

        std::string msg = v->dependency.name().as_str() + "==" +
                          v->dependency.version().to_string() + ": " +
                          rule_id + " - " +
                          (v->summary.has_value() ? *v->summary : summary);
        if (!v->fix_versions.empty()) {
            msg += " (fixed in " + v->fix_versions.back().to_string() + ")";
        }

        json result = {
            {"ruleId", rule_id},
            {"level", level},
            {"message", {{"text", std::move(msg)}}},
            {"locations",
             json::array({{
                 {"physicalLocation",
                  {{"artifactLocation",
                    {{"uri", artifact_uri.is_empty() ? "uv.lock"
                                                     : artifact_uri}}}}},
             }})},
            {"fingerprints",
             {{"primaryLocationLineHash",
               v->dependency.name().as_str() + ":" +
                   v->dependency.version().to_string() + ":" + rule_id}}},
        };
        results.push_back(std::move(result));
    }

    json sarif = {
        {"$schema", "https://json.schemastore.org/sarif-2.1.0.json"},
        {"version", "2.1.0"},
        {"runs",
         json::array({{
             {"tool",
              {{"driver",
                {{"name", "uv"},
                 {"informationUri", "https://github.com/astral-sh/uv"},
                 {"version", "0.14.0"},
                 {"rules", std::move(rules)}}}}},
             {"results", std::move(results)},
             {"artifacts",
              json::array({{
                  {"location",
                   {{"uri", artifact_uri.is_empty() ? "uv.lock"
                                                    : artifact_uri}}},
              }})},
         }})},
    };

    return sarif.dump(2);
}

std::string AuditReport::render(AuditOutputFormat format, bool use_color) const {
    switch (format) {
        case AuditOutputFormat::Text:
            return render_text(use_color);
        case AuditOutputFormat::Json:
            return render_json();
        case AuditOutputFormat::Sarif:
            return render_sarif();
    }
    return render_text(use_color);
}

} // namespace yv::audit
