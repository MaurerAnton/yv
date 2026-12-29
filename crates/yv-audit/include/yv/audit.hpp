#pragma once

// yv-audit: порт uv-audit 0.14.0 (C++20)
// Аудит зависимостей Python-проектов: OSV.dev API (querybatch + /v1/vulns/{id}),
// кэширование в yv-cache (CacheBucket::Osv), дедупликация по алиасам,
// разбор CVSS v3/v4, PEP 792 статусы проектов, правила игнорирования (IgnoreRule),
// фильтрация, детерминированная сортировка и рендеринг отчётов (text/JSON/SARIF).
// Пространство имён: yv::audit

#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "yv/cache.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/redacted.hpp"

namespace yv::audit {

// ============================================================================
// Базовые утилиты: Timestamp (RFC 3339 / jiff::Timestamp) и хэширование
// ============================================================================

/// Метка времени UTC с секундами и наносекундами (паритет с jiff::Timestamp).
struct Timestamp {
    int64_t seconds{0};      // секунды от Unix epoch (1970-01-01T00:00:00Z)
    uint32_t nanos{0};       // наносекунды [0, 999999999]

    static Timestamp now();
    static Timestamp from_unix_seconds(int64_t secs, uint32_t ns = 0) {
        return Timestamp{secs, ns};
    }

    /// Разобрать RFC 3339 timestamp (например, `2026-01-01T00:00:00Z` или с дробными секундами и смещением).
    static std::optional<Timestamp> parse(std::string_view s) noexcept;

    /// Форматировать в канонический RFC 3339 UTC (`YYYY-MM-DDTHH:MM:SSZ` или с дробной частью).
    std::string to_string() const;

    auto operator<=>(const Timestamp& o) const noexcept {
        if (seconds != o.seconds) return seconds <=> o.seconds;
        return nanos <=> o.nanos;
    }
    bool operator==(const Timestamp& o) const noexcept = default;

    bool is_zero() const noexcept { return seconds == 0 && nanos == 0; }
};

// ============================================================================
// Dependency, VulnerabilityID, AdverseStatus, Severity
// ============================================================================

/// Тип источника или свойства зависимости.
enum class DependencySource : uint8_t {
    Registry,
    Git,
    DirectUrl,
    Path,
    Editable,
    Virtual,
};

/// Разрешенная зависимость: нормализованное имя пакета и PEP 440 версия.
class Dependency {
public:
    Dependency() = default;
    Dependency(PackageName name, Version version)
        : name_(std::move(name)), version_(std::move(version)) {}
    Dependency(PackageName name, Version version, DependencySource source)
        : name_(std::move(name)), version_(std::move(version)), source_(source) {}

    static Dependency parse(std::string_view name, std::string_view version);

    const PackageName& name() const noexcept { return name_; }
    const Version& version() const noexcept { return version_; }
    DependencySource source() const noexcept { return source_; }

    void set_source(DependencySource s) noexcept { source_ = s; }
    Dependency with_source(DependencySource s) const {
        Dependency d = *this;
        d.source_ = s;
        return d;
    }

    std::string name_version() const {
        return name_.as_str() + " " + version_.to_string();
    }

    bool operator==(const Dependency& o) const noexcept {
        return name_ == o.name_ && version_ == o.version_;
    }
    std::strong_ordering operator<=>(const Dependency& o) const noexcept {
        if (auto c = name_ <=> o.name_; c != 0) return c;
        return version_ <=> o.version_;
    }

private:
    PackageName name_;
    Version version_;
    DependencySource source_{DependencySource::Registry};
};

/// Идентификатор уязвимости (CVE, GHSA, PYSEC, OSV, MAL и т.д.).
class VulnerabilityID {
public:
    VulnerabilityID() = default;
    explicit VulnerabilityID(std::string_view id) : id_(normalize(std::string(id))) {}

    static VulnerabilityID parse(std::string_view s) { return VulnerabilityID(s); }

    /// Нормализация идентификатора (trim и uppercase для стандартных префиксов CVE/GHSA/PYSEC/MAL).
    static std::string normalize(std::string id);

    const std::string& as_str() const noexcept { return id_; }
    const std::string& str() const noexcept { return id_; }
    std::string_view view() const noexcept { return id_; }

    bool empty() const noexcept { return id_.empty(); }

    /// Проверить, является ли идентификатор идентификатором вредоносного пакета (`MAL-*`).
    bool is_malware() const noexcept {
        return id_.size() >= 4 && id_.compare(0, 4, "MAL-") == 0;
    }

    /// Приоритет источника для выбора лучшего отображаемого ID:
    /// PYSEC > GHSA > CVE > прочие.
    int source_priority() const noexcept;

    bool operator==(const VulnerabilityID& o) const noexcept = default;
    std::strong_ordering operator<=>(const VulnerabilityID& o) const noexcept = default;

private:
    std::string id_;
};

struct IgnoreRule;

} // namespace yv::audit

namespace std {
template <>
struct hash<yv::audit::VulnerabilityID> {
    std::size_t operator()(const yv::audit::VulnerabilityID& id) const noexcept {
        return std::hash<std::string_view>{}(id.as_str());
    }
};
} // namespace std

namespace yv::audit {

/// Неблагоприятный статус проекта по PEP 792.
enum class AdverseStatus : uint8_t {
    Archived,
    Quarantined,
    Deprecated,
};

std::string_view to_str(AdverseStatus status) noexcept;
std::string_view to_str(DependencySource source) noexcept;

/// Степень серьёзности уязвимости.
enum class Severity : uint8_t {
    None,
    Low,
    Medium,
    High,
    Critical,
};

std::string_view to_str(Severity severity) noexcept;
std::optional<Severity> parse_severity(std::string_view s) noexcept;

// ============================================================================
// CVSS v3.x / v4.0 разбор и оценка
// ============================================================================

/// Разобранный CVSS-вектор или оценка.
struct CvssScore {
    std::string vector;                       // исходный вектор (например, "CVSS:3.1/AV:N/...")
    std::optional<std::string> version;       // "3.0", "3.1", "4.0" и т.д.
    std::optional<std::string> severity_type; // тип из OSV: "CVSS_V3", "CVSS_V4", ...
    std::optional<double> base_score;         // вычисленная базовая оценка [0.0, 10.0]
    std::optional<Severity> base_severity;    // качественная оценка Critical/High/Medium/Low/None
    std::optional<double> score;              // синоним base_score для совместимости

    bool valid() const noexcept { return base_severity.has_value() || base_score.has_value(); }
};

/// Вычислить рейтинг серьёзности по числовой оценке CVSS (0.0..10.0).
Severity severity_from_score(double score) noexcept;

/// Вычислить балл CVSS v3.0 / v3.1 базового вектора.
std::optional<double> calculate_cvss_v3_base_score(std::string_view vector) noexcept;

/// Вычислить балл CVSS v4.0 базового вектора (полный алгоритм FIRST MacroVector).
std::optional<double> calculate_cvss_v4_base_score(std::string_view vector) noexcept;

/// Разобрать и вычислить оценку из CVSS-вектора (v3.x или v4.0).
CvssScore parse_cvss(std::string_view vector) noexcept;

// ============================================================================
// Vulnerability, ProjectStatus, Finding, Findings
// ============================================================================

/// Уязвимость в разрешенной зависимости (паритет с uv_audit::types::Vulnerability).
struct Vulnerability {
    Dependency dependency;
    VulnerabilityID id;
    std::optional<std::string> summary;
    std::optional<std::string> description;
    std::optional<DisplaySafeUrl> link;
    std::vector<Version> fix_versions;
    std::vector<VulnerabilityID> aliases;
    std::optional<Timestamp> published;
    std::optional<Timestamp> modified;
    std::optional<Timestamp> withdrawn;
    std::optional<Severity> severity;
    std::optional<CvssScore> cvss;

    // Поля обратной совместимости для старого API
    std::string package;
    std::string version;
    std::string fix_version;

    Vulnerability() = default;

    /// Нормализовать summary: удалить крайние пробелы и переводы строк `\n` (как upstream).
    static std::optional<std::string> normalize_summary(std::optional<std::string> summary);

    /// Проверить, совпадает ли первичный ID или любой алиас с заданным ID.
    bool matches(const VulnerabilityID& candidate) const noexcept;

    /// Проверить совпадение по строковому идентификатору.
    bool matches(std::string_view candidate) const;

    /// Выбрать субъективно лучший идентификатор: PYSEC > GHSA > CVE > первичный ID.
    const VulnerabilityID& best_id() const noexcept;

    /// Вычислить общую Severity из разобранной CVSS-оценки.
    void compute_severity() noexcept;

    /// Заполнить поля обратной совместимости (`package`, `version`, `fix_version`).
    void sync_compat_fields();
};

/// Неблагоприятный статус проекта (паритет с uv_audit::types::ProjectStatus).
struct ProjectStatus {
    PackageName name;
    AdverseStatus status{AdverseStatus::Archived};
    std::optional<std::string> reason;
};

/// Вид находки аудита.
enum class FindingKind : uint8_t {
    Vulnerability,
    ProjectStatus,
};

/// Находка аудита: уязвимость зависимости либо неблагоприятный статус проекта.
class Finding {
public:
    Finding() = default;
    explicit Finding(Vulnerability vuln)
        : kind_(FindingKind::Vulnerability),
          vulnerability_(std::move(vuln)) {}
    explicit Finding(ProjectStatus status)
        : kind_(FindingKind::ProjectStatus),
          project_status_(std::move(status)) {}

    static Finding make_vulnerability(Vulnerability vuln) {
        return Finding(std::move(vuln));
    }
    static Finding make_project_status(ProjectStatus status) {
        return Finding(std::move(status));
    }

    FindingKind kind() const noexcept { return kind_; }
    bool is_vulnerability() const noexcept { return kind_ == FindingKind::Vulnerability; }
    bool is_project_status() const noexcept { return kind_ == FindingKind::ProjectStatus; }

    const Vulnerability& as_vulnerability() const;
    Vulnerability& as_vulnerability();
    const ProjectStatus& as_project_status() const;
    ProjectStatus& as_project_status();

private:
    FindingKind kind_{FindingKind::Vulnerability};
    Vulnerability vulnerability_;
    ProjectStatus project_status_;
};

/// Дедупликация группы OSV-записей для одной зависимости по перекрывающимся ID/алиасам.
/// Сохраняет свежайшую запись по `modified` (при равенстве — лексикографически меньший `id`),
/// объединяя все ID/алиасы в отсортированный дедуплицированный список (паритет с `Vulnerability::deduplicate`).
std::vector<Vulnerability> deduplicate_vulnerabilities(const std::vector<Vulnerability>& records);

/// Коллекция находок аудита с методами фильтрации, игнорирования и сортировки.
class Findings {
public:
    Findings() = default;
    explicit Findings(std::vector<Finding> items) : items_(std::move(items)) {}

    void add(Finding finding) { items_.push_back(std::move(finding)); }
    void add_vulnerability(Vulnerability vuln) {
        items_.emplace_back(std::move(vuln));
    }
    void add_project_status(ProjectStatus status) {
        items_.emplace_back(std::move(status));
    }
    void extend(Findings other);
    void extend(std::vector<Finding> items);

    const std::vector<Finding>& items() const noexcept { return items_; }
    std::vector<Finding>& items() noexcept { return items_; }
    std::vector<Finding> into_vec() && noexcept { return std::move(items_); }

    bool empty() const noexcept { return items_.empty(); }
    std::size_t size() const noexcept { return items_.size(); }
    void clear() noexcept { items_.clear(); }

    std::vector<const Vulnerability*> vulnerabilities() const;
    std::vector<const ProjectStatus*> project_statuses() const;
    std::size_t vulnerability_count() const noexcept;
    std::size_t project_status_count() const noexcept;

    bool has_vulnerabilities() const noexcept { return vulnerability_count() > 0; }

    /// Отсортировать находки детерминированно:
    /// сначала уязвимости по (package_name, version, display_id, primary_id),
    /// затем статусы проектов по (name, status).
    void sort();

    /// Отфильтровать находки согласно набору правил игнорирования.
    /// Возвращает новый объект Findings и заполняет множество сработавших ID правил.
    Findings apply_ignores(const std::vector<IgnoreRule>& rules,
                           std::unordered_set<VulnerabilityID>& matched_ignores) const;

private:
    std::vector<Finding> items_;
};

// ============================================================================
// Правила игнорирования уязвимостей (IgnoreRule)
// ============================================================================

/// Дата истечения правила игнорирования (YYYY-MM-DD, UTC).
struct IgnoreDate {
    int year{0};
    int month{0};
    int day{0};

    static std::optional<IgnoreDate> parse(std::string_view s) noexcept;
    std::string to_string() const;

    /// Проверить, истекла ли дата относительно переданного момента (включительно: после конца дня UTC).
    bool is_expired_at(const Timestamp& now) const noexcept;
    bool is_expired_now() const noexcept;

    auto operator<=>(const IgnoreDate& o) const noexcept = default;
    bool operator==(const IgnoreDate& o) const noexcept = default;
};

/// Правило игнорирования уязвимости: по ID/алиасу, опционально до даты и/или без исправлений.
struct IgnoreRule {
    const VulnerabilityID* id_ptr{nullptr};
    std::optional<VulnerabilityID> owned_id;
    std::optional<IgnoreDate> until;
    bool ignore_unfixed{false};

    static IgnoreRule by_id(VulnerabilityID id,
                            std::optional<IgnoreDate> until = std::nullopt,
                            bool unfixed = false);
    static IgnoreRule unfixed(VulnerabilityID id);

    /// Спецификация строки вида `VULN-ID` или `VULN-ID@2026-01-01` или `VULN-ID;unfixed`.
    static IgnoreRule parse(std::string_view spec);

    const VulnerabilityID& vulnerability_id() const {
        return id_ptr ? *id_ptr : *owned_id;
    }

    /// Подходит ли правило к данной уязвимости с учётом алиасов, даты и наличия исправлений.
    bool matches(const Vulnerability& vuln, const Timestamp& now) const noexcept;
};

// ============================================================================
// Отчёты аудита: AuditReport (текст, JSON, SARIF)
// ============================================================================

/// Формат вывода отчёта аудита.
enum class AuditOutputFormat : uint8_t {
    Text,
    Json,
    Sarif,
};

/// Сводка и полный отчёт аудита.
struct AuditReport {
    std::size_t n_packages{0};
    Findings findings;
    std::unordered_set<VulnerabilityID> matched_ignores;
    std::string artifact_uri{"uv.lock"};

    std::size_t exit_code() const noexcept { return findings.has_vulnerabilities() ? 1 : 0; }
    bool failed() const noexcept { return findings.has_vulnerabilities(); }

    /// Отрендерить человекочитаемый текстовый отчёт (паритет с uv audit).
    std::string render_text(bool use_color = false) const;

    /// Отрендерить структурированный JSON-отчёт (паритет с uv_audit_operations::json).
    std::string render_json() const;

    /// Отрендерить SARIF 2.1.0 отчёт.
    std::string render_sarif() const;

    /// Отрендерить в заданном формате.
    std::string render(AuditOutputFormat format = AuditOutputFormat::Text,
                       bool use_color = false) const;
};

// ============================================================================
// Сервис аудита: базовый интерфейс и PEP 792 ProjectStatusAudit
// ============================================================================

/// Формат сервиса уязвимостей (паритет с VulnerabilityServiceFormat).
enum class VulnerabilityServiceFormat : uint8_t {
    Osv,
};

/// Базовый интерфейс сервиса уязвимостей.
class VulnerabilityService {
public:
    virtual ~VulnerabilityService() = default;
    virtual std::vector<Finding> query_batch(
        const std::vector<Dependency>& dependencies) = 0;
};

/// Аудит неблагоприятных статусов проектов по PEP 792 через кастомный провайдер.
class ProjectStatusAudit {
public:
    using Fetcher = std::function<std::optional<ProjectStatus>(const PackageName&)>;

    explicit ProjectStatusAudit(Fetcher fetcher) : fetcher_(std::move(fetcher)) {}

    /// Поставить в очередь запросы статуса для проектов (транзиентные ошибки пропускаются).
    Findings query_batch(const std::vector<PackageName>& projects) const;

    /// Преобразовать PEP 792 статус в AdverseStatus (Active -> nullopt).
    static std::optional<AdverseStatus> to_adverse(std::string_view status) noexcept;

private:
    Fetcher fetcher_;
};

// ============================================================================
// Сервис OSV.dev: OsvClient / OsvService
// ============================================================================

/// Базовый URL официального OSV API.
inline constexpr std::string_view OSV_API_BASE = "https://api.osv.dev/";

/// Размер батча запросов в `/v1/querybatch` (паритет с OSV_QUERY_BATCH_SIZE).
inline constexpr std::size_t OSV_QUERY_BATCH_SIZE = 1000;

/// TTL кэша записей уязвимостей в секундах (10 минут, паритет с VULN_CACHE_CONTROL).
inline constexpr int64_t OSV_VULN_CACHE_TTL_SECONDS = 600;

/// Фильтр OSV-запросов (паритет с osv::Filter).
enum class OsvFilter : uint8_t {
    All,
    Malware,
};

bool osv_filter_matches(OsvFilter filter, std::string_view id) noexcept;

/// Тип события диапазона OSV.
struct OsvEvent {
    enum class Kind : uint8_t {
        Introduced,
        Fixed,
        LastAffected,
        Limit,
        Unknown,
    };

    Kind kind{Kind::Unknown};
    std::string value;
};

/// Тип диапазона версий OSV.
enum class OsvRangeType : uint8_t {
    Semver,
    Ecosystem,
    Git,
    Other,
};

OsvRangeType parse_osv_range_type(std::string_view s) noexcept;

/// Диапазон версий в OSV-записи.
struct OsvRange {
    OsvRangeType range_type{OsvRangeType::Other};
    std::vector<OsvEvent> events;
};

/// Пакет в OSV-записи.
struct OsvPackage {
    std::string name;
    std::string ecosystem;
};

/// Затронутый пакет в OSV-записи.
struct OsvAffected {
    std::optional<OsvPackage> package;
    std::optional<std::vector<OsvRange>> ranges;
};

/// Тип ссылки в OSV-записи.
enum class OsvReferenceType : uint8_t {
    Advisory,
    Article,
    Detection,
    Discussion,
    Report,
    Fix,
    Introduced,
    Package,
    Evidence,
    Web,
    Other,
};

OsvReferenceType parse_osv_reference_type(std::string_view s) noexcept;

/// Ссылка на внешний ресурс в OSV-записи.
struct OsvReference {
    OsvReferenceType reference_type{OsvReferenceType::Other};
    std::string url;
};

/// Сырая OSV-запись уязвимости (паритет с `osv::Vulnerability`).
struct OsvVulnerabilityRecord {
    std::string id;
    Timestamp modified;
    std::optional<std::string> schema_version;
    std::optional<std::string> summary;
    std::optional<std::string> details;
    std::optional<Timestamp> published;
    std::optional<Timestamp> withdrawn;
    std::optional<std::vector<OsvAffected>> affected;
    std::optional<std::vector<std::string>> aliases;
    std::optional<std::vector<OsvReference>> references;
    std::optional<CvssScore> cvss;

    /// Все идентификаторы записи: первичный `id` и `aliases`.
    std::vector<std::string> all_ids() const;
};

/// Разобранный OSV JSON-ответ детального эндпоинта `/v1/vulns/{id}`.
std::optional<OsvVulnerabilityRecord> parse_osv_vulnerability_json(
    std::string_view json_body);

/// Одна запись ответа `/v1/querybatch`.
struct OsvQueryBatchResult {
    std::vector<std::string> vuln_ids;
    std::optional<std::string> next_page_token;
};

/// Разобранный OSV JSON-ответ эндпоинта `/v1/querybatch`.
std::optional<std::vector<OsvQueryBatchResult>> parse_osv_query_batch_json(
    std::string_view json_body);

/// Преобразовать сырую OSV-запись в Finding (паритет с `vulnerability_to_finding`).
Finding osv_record_to_finding(
    const Dependency& dependency,
    OsvVulnerabilityRecord record,
    const std::unordered_set<VulnerabilityID>& advisory_ids);

/// Конфигурация HTTP/кэша для OSV-клиента.
struct OsvClientOptions {
    std::optional<std::string> base_url;  // по умолчанию https://api.osv.dev/
    int timeout_seconds{30};
    bool offline{false};                  // запрет сетевых запросов (только чтение кэша)
    bool use_cache{true};                 // чтение/запись кэша в CacheBucket::Osv
    bool allow_response_cache{false};     // кэшировать detail-запросы с TTL 600с
    std::size_t max_retries{2};           // количество повторов при 5xx/сетевых ошибках
    std::size_t batch_size{OSV_QUERY_BATCH_SIZE};
    int64_t cache_ttl_seconds{OSV_VULN_CACHE_TTL_SECONDS};
    std::size_t max_concurrent_fetches{8};
};

/// Ошибка взаимодействия с сервисом OSV.
class OsvError : public std::runtime_error {
public:
    enum class Kind : uint8_t {
        Url,
        Http,
        MalformedResponse,
        OfflineCacheMiss,
        MalformedRecord,
    };

    OsvError(Kind kind, const std::string& message)
        : std::runtime_error(message), kind_(kind) {}

    Kind kind() const noexcept { return kind_; }

private:
    Kind kind_;
};

/// HTTP-клиент OSV.dev поверх libcurl с дисковым кэшем в `CacheBucket::Osv`.
class OsvService final : public VulnerabilityService {
public:
    /// Создать клиент OSV с кэшем, опциями и опциональным пользовательским HTTP-транспортом.
    explicit OsvService(yv::cache::Cache cache,
                        OsvClientOptions options = {});

    OsvService(yv::cache::Cache cache,
               OsvClientOptions options,
               std::function<std::string(const std::string& method,
                                         const std::string& url,
                                         const std::optional<std::string>& body,
                                         std::vector<std::string>& response_headers)>
                   transport);

    const std::string& base_url() const noexcept { return base_url_; }
    const OsvClientOptions& options() const noexcept { return options_; }
    const yv::cache::Cache& cache() const noexcept { return cache_; }

    /// Запросить идентификаторы уязвимостей через `/v1/querybatch` (с разбиением на батчи
    /// по 1000 и ленивой пагинацией `next_page_token`).
    std::map<Dependency, std::unordered_set<VulnerabilityID>>
    query_identifiers(const std::vector<Dependency>& dependencies,
                      OsvFilter filter = OsvFilter::All);

    /// Запросить полные записи уязвимостей и вернуть список Finding в порядке зависимостей.
    std::vector<Finding> query_batch(const std::vector<Dependency>& dependencies) override;

    /// Перегрузка с фильтром OSV.
    std::vector<Finding> query_batch(const std::vector<Dependency>& dependencies,
                                     OsvFilter filter);

    /// Загрузить полную запись уязвимости по ID через `/v1/vulns/{id}` (с кэшированием).
    OsvVulnerabilityRecord fetch_vuln(const std::string& id);

    /// Путь к файлу кэша для записи уязвимости в `CacheBucket::Osv`.
    std::filesystem::path vuln_cache_entry(const std::string& id) const;

    /// Преобразовать OSV-запись в Finding.
    static Finding vulnerability_to_finding(
        const Dependency& dependency,
        OsvVulnerabilityRecord record,
        const std::unordered_set<VulnerabilityID>& advisory_ids);

private:
    std::string build_url(std::string_view relative_path) const;
    std::string http_request(const std::string& method,
                             const std::string& url,
                             const std::optional<std::string>& body,
                             std::vector<std::string>* out_headers = nullptr);
    std::optional<std::string> read_cache(const std::string& id) const;
    void write_cache(const std::string& id, const std::string& payload) const;

    yv::cache::Cache cache_;
    OsvClientOptions options_;
    std::string base_url_;
    std::function<std::string(const std::string&,
                              const std::string&,
                              const std::optional<std::string>&,
                              std::vector<std::string>&)>
        transport_;
};

// Псевдоним для совместимости с именованием из задания
using OsvClient = OsvService;

// ============================================================================
// Функции обратной совместимости (старый API yv-audit)
// ============================================================================

std::vector<Vulnerability> check(const std::string& requirements_file);
std::vector<Vulnerability> check_package(const std::string& name,
                                         const std::string& version);

} // namespace yv::audit

// Специализации std::hash
namespace std {

template <>
struct hash<yv::audit::Dependency> {
    std::size_t operator()(const yv::audit::Dependency& d) const noexcept {
        std::size_t h1 = std::hash<yv::PackageName>{}(d.name());
        std::size_t h2 = std::hash<std::string>{}(d.version().to_string());
        return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
    }
};

} // namespace std
