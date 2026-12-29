// yv-audit: базовые типы, Timestamp, IgnoreRule, Finding, Findings, дедупликация
#include "yv/audit.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <unordered_set>

namespace yv::audit {

namespace {

// Проверка високосного года по григорианскому календарю
bool is_leap_year(int64_t y) noexcept {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

// Количество дней в месяце [1..12]
int days_in_month(int64_t y, int m) noexcept {
    static constexpr int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) return 0;
    if (m == 2 && is_leap_year(y)) return 29;
    return kDays[m - 1];
}

// Преобразовать дату (год, месяц 1..12, день 1..31) в число дней от 1970-01-01 (алгоритм Хауарда Хиннанта)
int64_t days_from_civil(int64_t y, unsigned m, unsigned d) noexcept {
    y -= (m <= 2);
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

// Обратное преобразование числа дней от 1970-01-01 в (год, месяц 1..12, день 1..31)
void civil_from_days(int64_t z, int64_t& y, unsigned& m, unsigned& d) noexcept {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = static_cast<int64_t>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2);
}

// Разобрать целое число фиксированной/переменной ширины из string_view
std::optional<int> parse_int_sv(std::string_view s, size_t pos, size_t len) noexcept {
    if (pos + len > s.size()) return std::nullopt;
    int val = 0;
    for (size_t i = 0; i < len; ++i) {
        char c = s[pos + i];
        if (c < '0' || c > '9') return std::nullopt;
        val = val * 10 + (c - '0');
    }
    return val;
}

} // namespace

// ============================================================================
// Timestamp
// ============================================================================

Timestamp Timestamp::now() {
    auto tp = std::chrono::system_clock::now();
    auto dur = tp.time_since_epoch();
    auto secs = std::chrono::duration_cast<std::chrono::seconds>(dur);
    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(dur - secs);
    return Timestamp{static_cast<int64_t>(secs.count()),
                     static_cast<uint32_t>(ns.count())};
}

std::optional<Timestamp> Timestamp::parse(std::string_view s) noexcept {
    // Ожидаемый формат RFC 3339: YYYY-MM-DD[T|t| ]HH:MM:SS[.fraction][Z|z|+HH:MM|-HH:MM]
    if (s.size() < 20) return std::nullopt;

    auto y_opt = parse_int_sv(s, 0, 4);
    auto m_opt = parse_int_sv(s, 5, 2);
    auto d_opt = parse_int_sv(s, 8, 2);
    if (!y_opt || !m_opt || !d_opt) return std::nullopt;
    if (s[4] != '-' || s[7] != '-') return std::nullopt;
    if (s[10] != 'T' && s[10] != 't' && s[10] != ' ') return std::nullopt;

    auto hh_opt = parse_int_sv(s, 11, 2);
    auto mm_opt = parse_int_sv(s, 14, 2);
    auto ss_opt = parse_int_sv(s, 17, 2);
    if (!hh_opt || !mm_opt || !ss_opt) return std::nullopt;
    if (s[13] != ':' || s[16] != ':') return std::nullopt;

    const int year = *y_opt;
    const int month = *m_opt;
    const int day = *d_opt;
    const int hour = *hh_opt;
    const int minute = *mm_opt;
    const int second = *ss_opt;

    if (month < 1 || month > 12) return std::nullopt;
    if (day < 1 || day > days_in_month(year, month)) return std::nullopt;
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 60) {
        return std::nullopt;
    }

    size_t pos = 19;
    uint32_t nanos = 0;
    if (pos < s.size() && s[pos] == '.') {
        ++pos;
        size_t digits = 0;
        uint64_t frac = 0;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
            if (digits < 9) {
                frac = frac * 10 + static_cast<uint64_t>(s[pos] - '0');
                ++digits;
            }
            ++pos;
        }
        if (digits == 0) return std::nullopt;
        while (digits < 9) {
            frac *= 10;
            ++digits;
        }
        nanos = static_cast<uint32_t>(frac);
    }

    int64_t tz_offset_secs = 0;
    if (pos >= s.size() || s[pos] == 'Z' || s[pos] == 'z') {
        tz_offset_secs = 0;
    } else if (s[pos] == '+' || s[pos] == '-') {
        const int sign = (s[pos] == '+') ? 1 : -1;
        if (pos + 6 > s.size() || s[pos + 3] != ':') return std::nullopt;
        auto th = parse_int_sv(s, pos + 1, 2);
        auto tm = parse_int_sv(s, pos + 4, 2);
        if (!th || !tm || *th > 23 || *tm > 59) return std::nullopt;
        tz_offset_secs = sign * (*th * 3600 + *tm * 60);
    } else {
        return std::nullopt;
    }

    // Переводим локальное время в UTC
    const int64_t days = days_from_civil(year, static_cast<unsigned>(month),
                                         static_cast<unsigned>(day));
    const int64_t secs = days * 86400 + hour * 3600 + minute * 60 + second - tz_offset_secs;
    return Timestamp{secs, nanos};
}

std::string Timestamp::to_string() const {
    int64_t days = seconds / 86400;
    int64_t rem = seconds % 86400;
    if (rem < 0) {
        rem += 86400;
        --days;
    }
    int64_t y = 0;
    unsigned m = 0;
    unsigned d = 0;
    civil_from_days(days, y, m, d);

    const int64_t hh = rem / 3600;
    const int64_t mm = (rem % 3600) / 60;
    const int64_t ss = rem % 60;

    char buf[64];
    std::snprintf(buf, sizeof(buf), "%04lld-%02u-%02uT%02lld:%02lld:%02lld",
                  static_cast<long long>(y), m, d,
                  static_cast<long long>(hh), static_cast<long long>(mm),
                  static_cast<long long>(ss));
    std::string out(buf);
    if (nanos > 0) {
        char fbuf[16];
        std::snprintf(fbuf, sizeof(fbuf), ".%09u", nanos);
        std::string frac(fbuf);
        while (!frac.empty() && frac.back() == '0') frac.pop_back();
        out += frac;
    }
    out += 'Z';
    return out;
}

// ============================================================================
// Dependency
// ============================================================================

Dependency Dependency::parse(std::string_view name, std::string_view version) {
    auto pkg = PackageName::try_parse(name);
    if (!pkg) {
        throw InvalidNameError(std::string(name));
    }
    return Dependency(std::move(*pkg), Version::parse(version));
}

// ============================================================================
// VulnerabilityID
// ============================================================================

std::string VulnerabilityID::normalize(std::string id) {
    // Удаляем ведущие и завершающие пробельные символы
    size_t start = 0;
    while (start < id.size() && std::isspace(static_cast<unsigned char>(id[start]))) {
        ++start;
    }
    size_t end = id.size();
    while (end > start && std::isspace(static_cast<unsigned char>(id[end - 1]))) {
        --end;
    }
    id = id.substr(start, end - start);

    // Нормализуем регистр стандартных префиксов баз уязвимостей
    static constexpr std::string_view kKnownPrefixes[] = {
        "CVE-", "GHSA-", "PYSEC-", "MAL-", "OSV-", "RUSTSEC-", "GO-",
    };
    for (std::string_view prefix : kKnownPrefixes) {
        if (id.size() >= prefix.size()) {
            bool match = true;
            for (size_t i = 0; i < prefix.size(); ++i) {
                if (std::toupper(static_cast<unsigned char>(id[i])) !=
                    static_cast<unsigned char>(prefix[i])) {
                    match = false;
                    break;
                }
            }
            if (match) {
                for (size_t i = 0; i < prefix.size(); ++i) {
                    id[i] = static_cast<char>(
                        std::toupper(static_cast<unsigned char>(id[i])));
                }
                break;
            }
        }
    }
    return id;
}

int VulnerabilityID::source_priority() const noexcept {
    if (id_.starts_with("PYSEC-")) return 0;
    if (id_.starts_with("GHSA-")) return 1;
    if (id_.starts_with("CVE-")) return 2;
    return 3;
}

// ============================================================================
// Перечисления: to_str / parse
// ============================================================================

std::string_view to_str(AdverseStatus status) noexcept {
    switch (status) {
        case AdverseStatus::Archived:    return "archived";
        case AdverseStatus::Quarantined: return "quarantined";
        case AdverseStatus::Deprecated:  return "deprecated";
    }
    return "unknown";
}

std::string_view to_str(DependencySource source) noexcept {
    switch (source) {
        case DependencySource::Registry:  return "registry";
        case DependencySource::Git:       return "git";
        case DependencySource::DirectUrl: return "direct_url";
        case DependencySource::Path:      return "path";
        case DependencySource::Editable:  return "editable";
        case DependencySource::Virtual:   return "virtual";
    }
    return "unknown";
}

std::string_view to_str(Severity severity) noexcept {
    switch (severity) {
        case Severity::None:     return "none";
        case Severity::Low:      return "low";
        case Severity::Medium:   return "medium";
        case Severity::High:     return "high";
        case Severity::Critical: return "critical";
    }
    return "none";
}

std::optional<Severity> parse_severity(std::string_view s) noexcept {
    std::string lower;
    lower.reserve(s.size());
    for (char c : s) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (lower == "none" || lower == "unknown") return Severity::None;
    if (lower == "low") return Severity::Low;
    if (lower == "medium" || lower == "moderate") return Severity::Medium;
    if (lower == "high") return Severity::High;
    if (lower == "critical") return Severity::Critical;
    return std::nullopt;
}

// ============================================================================
// Vulnerability
// ============================================================================

std::optional<std::string> Vulnerability::normalize_summary(
    std::optional<std::string> summary) {
    if (!summary.has_value()) return std::nullopt;
    // Нормализуем пробелы и переносы строк (паритет с upstream)
    std::string trimmed;
    trimmed.reserve(summary->size());
    for (char c : *summary) {
        if (c != '\n') trimmed.push_back(c);
    }
    size_t start = 0;
    while (start < trimmed.size() &&
           std::isspace(static_cast<unsigned char>(trimmed[start]))) {
        ++start;
    }
    size_t end = trimmed.size();
    while (end > start &&
           std::isspace(static_cast<unsigned char>(trimmed[end - 1]))) {
        --end;
    }
    return trimmed.substr(start, end - start);
}

// Вычислить общую Severity уязвимости из CVSS-оценки (если присутствует)
void Vulnerability::compute_severity() noexcept {
    if (cvss.has_value() && cvss->base_severity.has_value()) {
        severity = cvss->base_severity;
    }
}

bool Vulnerability::matches(const VulnerabilityID& candidate) const noexcept {
    if (id == candidate) return true;
    for (const auto& alias : aliases) {
        if (alias == candidate) return true;
    }
    return false;
}

bool Vulnerability::matches(std::string_view candidate) const {
    return matches(VulnerabilityID(candidate));
}

const VulnerabilityID& Vulnerability::best_id() const noexcept {
    // Приоритет: PYSEC-, затем GHSA-, затем CVE-, затем первичный ID
    static constexpr std::string_view kPrefixes[] = {"PYSEC-", "GHSA-", "CVE-"};
    for (std::string_view prefix : kPrefixes) {
        if (id.as_str().starts_with(prefix)) return id;
        for (const auto& alias : aliases) {
            if (alias.as_str().starts_with(prefix)) return alias;
        }
    }
    return id;
}

void Vulnerability::sync_compat_fields() {
    compute_severity();
    package = dependency.name().as_str();
    version = dependency.version().to_string();
    if (!fix_versions.empty()) {
        fix_version = fix_versions.back().to_string();
    } else {
        fix_version.clear();
    }
}

// ============================================================================
// Finding
// ============================================================================

const Vulnerability& Finding::as_vulnerability() const {
    if (kind_ != FindingKind::Vulnerability) {
        throw std::logic_error("Finding is not a Vulnerability");
    }
    return vulnerability_;
}

Vulnerability& Finding::as_vulnerability() {
    if (kind_ != FindingKind::Vulnerability) {
        throw std::logic_error("Finding is not a Vulnerability");
    }
    return vulnerability_;
}

const ProjectStatus& Finding::as_project_status() const {
    if (kind_ != FindingKind::ProjectStatus) {
        throw std::logic_error("Finding is not a ProjectStatus");
    }
    return project_status_;
}

ProjectStatus& Finding::as_project_status() {
    if (kind_ != FindingKind::ProjectStatus) {
        throw std::logic_error("Finding is not a ProjectStatus");
    }
    return project_status_;
}

// ============================================================================
// Дедупликация OSV-записей (паритет с Vulnerability::deduplicate)
// ============================================================================

std::vector<Vulnerability> deduplicate_vulnerabilities(
    const std::vector<Vulnerability>& records) {
    auto ids_of = [](const Vulnerability& v) {
        std::unordered_set<std::string> set;
        set.insert(v.id.as_str());
        for (const auto& a : v.aliases) {
            set.insert(a.as_str());
        }
        return set;
    };

    auto record_overlaps = [&ids_of](const Vulnerability& group,
                                     const std::unordered_set<std::string>& incoming) {
        if (incoming.contains(group.id.as_str())) return true;
        for (const auto& a : group.aliases) {
            if (incoming.contains(a.as_str())) return true;
        }
        return false;
    };

    std::vector<Vulnerability> groups;
    for (const auto& record : records) {
        auto incoming_ids = ids_of(record);
        size_t first = groups.size();
        for (size_t i = 0; i < groups.size(); ++i) {
            if (record_overlaps(groups[i], incoming_ids)) {
                first = i;
                break;
            }
        }

        Vulnerability newest = record;
        std::vector<Vulnerability> kept;
        kept.reserve(groups.size() + 1);
        for (size_t i = 0; i < groups.size(); ++i) {
            if (i >= first && record_overlaps(groups[i], incoming_ids)) {
                Vulnerability other = std::move(groups[i]);
                // Выбираем более свежую запись по modified; при равенстве — меньший id
                auto newer_mod = [](const std::optional<Timestamp>& a,
                                    const std::optional<Timestamp>& b) {
                    // Отсутствующий timestamp считается минимальным
                    if (!a.has_value() && !b.has_value()) return false;
                    if (!a.has_value()) return false;
                    if (!b.has_value()) return true;
                    return *a > *b;
                };
                bool other_wins = false;
                if (newer_mod(other.modified, newest.modified)) {
                    other_wins = true;
                } else if (other.modified == newest.modified &&
                           other.id < newest.id) {
                    other_wins = true;
                }
                if (other_wins) {
                    std::swap(newest, other);
                }

                // Объединяем ID и алиасы other в newest
                newest.aliases.push_back(other.id);
                for (const auto& oa : other.aliases) {
                    newest.aliases.push_back(oa);
                }
                newest.aliases.erase(
                    std::remove_if(newest.aliases.begin(), newest.aliases.end(),
                                   [&newest](const VulnerabilityID& vid) {
                                       return vid == newest.id;
                                   }),
                    newest.aliases.end());
                std::sort(newest.aliases.begin(), newest.aliases.end());
                newest.aliases.erase(
                    std::unique(newest.aliases.begin(), newest.aliases.end()),
                    newest.aliases.end());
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

// ============================================================================
// Findings
// ============================================================================

void Findings::extend(Findings other) {
    extend(std::move(other.items_));
}

void Findings::extend(std::vector<Finding> items) {
    items_.reserve(items_.size() + items.size());
    for (auto& item : items) {
        items_.push_back(std::move(item));
    }
}

std::vector<const Vulnerability*> Findings::vulnerabilities() const {
    std::vector<const Vulnerability*> out;
    for (const auto& f : items_) {
        if (f.is_vulnerability()) {
            out.push_back(&f.as_vulnerability());
        }
    }
    return out;
}

std::vector<const ProjectStatus*> Findings::project_statuses() const {
    std::vector<const ProjectStatus*> out;
    for (const auto& f : items_) {
        if (f.is_project_status()) {
            out.push_back(&f.as_project_status());
        }
    }
    return out;
}

std::size_t Findings::vulnerability_count() const noexcept {
    std::size_t n = 0;
    for (const auto& f : items_) {
        if (f.is_vulnerability()) ++n;
    }
    return n;
}

std::size_t Findings::project_status_count() const noexcept {
    std::size_t n = 0;
    for (const auto& f : items_) {
        if (f.is_project_status()) ++n;
    }
    return n;
}

void Findings::sort() {
    std::stable_sort(
        items_.begin(), items_.end(),
        [](const Finding& a, const Finding& b) {
            if (a.kind() != b.kind()) {
                return a.kind() == FindingKind::Vulnerability;
            }
            if (a.is_vulnerability()) {
                const auto& va = a.as_vulnerability();
                const auto& vb = b.as_vulnerability();
                if (auto c = va.dependency.name() <=> vb.dependency.name(); c != 0) {
                    return c < 0;
                }
                if (auto c = va.dependency.version() <=> vb.dependency.version();
                    c != 0) {
                    return c < 0;
                }
                if (auto c = va.best_id() <=> vb.best_id(); c != 0) {
                    return c < 0;
                }
                return va.id < vb.id;
            }
            const auto& sa = a.as_project_status();
            const auto& sb = b.as_project_status();
            if (auto c = sa.name <=> sb.name; c != 0) {
                return c < 0;
            }
            return static_cast<uint8_t>(sa.status) <
                   static_cast<uint8_t>(sb.status);
        });
}

Findings Findings::apply_ignores(
    const std::vector<IgnoreRule>& rules,
    std::unordered_set<VulnerabilityID>& matched_ignores) const {
    const Timestamp now = Timestamp::now();
    Findings out;
    for (const auto& finding : items_) {
        if (finding.is_project_status()) {
            // Неблагоприятные статусы проектов не подавляются правилами CVE
            out.add(finding);
            continue;
        }
        const auto& vuln = finding.as_vulnerability();
        bool ignored = false;
        for (const auto& rule : rules) {
            if (rule.matches(vuln, now)) {
                matched_ignores.insert(rule.vulnerability_id());
                // Правило игнорирования всегда подавляет уязвимость при совпадении
                ignored = true;
            }
        }
        if (!ignored) {
            out.add(finding);
        }
    }
    return out;
}

// ============================================================================
// IgnoreDate и IgnoreRule
// ============================================================================

std::optional<IgnoreDate> IgnoreDate::parse(std::string_view s) noexcept {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return std::nullopt;
    auto y = parse_int_sv(s, 0, 4);
    auto m = parse_int_sv(s, 5, 2);
    auto d = parse_int_sv(s, 8, 2);
    if (!y || !m || !d) return std::nullopt;
    if (*m < 1 || *m > 12) return std::nullopt;
    if (*d < 1 || *d > days_in_month(*y, *m)) return std::nullopt;
    return IgnoreDate{*y, *m, *d};
}

std::string IgnoreDate::to_string() const {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", year, month, day);
    return std::string(buf);
}

bool IgnoreDate::is_expired_at(const Timestamp& now) const noexcept {
    // Правило действует до конца указанного дня UTC включительно
    const int64_t end_secs =
        days_from_civil(year, static_cast<unsigned>(month),
                        static_cast<unsigned>(day)) *
            86400 +
        86400;
    return now.seconds >= end_secs;
}

bool IgnoreDate::is_expired_now() const noexcept {
    return is_expired_at(Timestamp::now());
}

IgnoreRule IgnoreRule::by_id(VulnerabilityID id,
                             std::optional<IgnoreDate> until,
                             bool unfixed) {
    IgnoreRule r;
    r.owned_id = std::move(id);
    r.id_ptr = &(*r.owned_id);
    r.until = until;
    r.ignore_unfixed = unfixed;
    return r;
}

IgnoreRule IgnoreRule::unfixed(VulnerabilityID id) {
    return IgnoreRule::by_id(std::move(id), std::nullopt, true);
}

IgnoreRule IgnoreRule::parse(std::string_view spec) {
    // Поддерживаем форматы: "CVE-2026-1234", "CVE-2026-1234@2026-12-31", "CVE-2026-1234;unfixed"
    std::string_view id_part = spec;
    std::optional<IgnoreDate> until;
    bool unfixed = false;

    if (size_t semi = spec.find(';'); semi != std::string_view::npos) {
        std::string_view flags = spec.substr(semi + 1);
        id_part = spec.substr(0, semi);
        if (flags.find("unfixed") != std::string_view::npos) {
            unfixed = true;
        }
    }
    if (size_t at = id_part.find('@'); at != std::string_view::npos) {
        std::string_view date_part = id_part.substr(at + 1);
        until = IgnoreDate::parse(date_part);
        id_part = id_part.substr(0, at);
    }
    return IgnoreRule::by_id(VulnerabilityID(id_part), until, unfixed);
}

bool IgnoreRule::matches(const Vulnerability& vuln,
                         const Timestamp& now) const noexcept {
    if (!vuln.matches(vulnerability_id())) {
        return false;
    }
    if (ignore_unfixed && !vuln.fix_versions.empty()) {
        // Правило "until fixed" не срабатывает, если исправление уже доступно
        return false;
    }
    if (until.has_value() && until->is_expired_at(now)) {
        // Истекшее правило больше не подавляет уязвимость
        return false;
    }
    return true;
}

} // namespace yv::audit
