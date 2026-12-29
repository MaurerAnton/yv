#pragma once

// yv-bin-install: порт uv-bin-install 0.14.0 (C++20)
// Загрузка, проверка, кэширование и распаковка автономных бинарных утилит (ruff, ty, uv/yv).
// Загрузка выполняется напрямую через libcurl (без внешних оболочек и shell-команд).

#include "yv/cache.hpp"
#include "yv/distribution_filename.hpp"
#include "yv/extract.hpp"
#include "yv/pep440.hpp"
#include "yv/platform.hpp"
#include "yv/redacted.hpp"
#include "yv/static.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::bin_install {

namespace fs = std::filesystem;

// ============================================================
// Константы URL (паритет с uv-bin-install/src/lib.rs)
// ============================================================

inline constexpr std::string_view RUFF_GITHUB_URL_PREFIX =
    "https://github.com/astral-sh/ruff/releases/download/";
inline constexpr std::string_view TY_GITHUB_URL_PREFIX =
    "https://github.com/astral-sh/ty/releases/download/";
inline constexpr std::string_view UV_GITHUB_URL_PREFIX =
    "https://github.com/astral-sh/uv/releases/download/";

inline constexpr std::string_view RUFF_MIRROR_SUFFIX =
    "/github/ruff/releases/download/";
inline constexpr std::string_view TY_MIRROR_SUFFIX =
    "/github/ty/releases/download/";
inline constexpr std::string_view VERSIONS_MANIFEST_MIRROR_SUFFIX =
    "/github/versions/main/v1";
inline constexpr std::string_view VERSIONS_MANIFEST_URL =
    "https://raw.githubusercontent.com/astral-sh/versions/main/v1";

// ============================================================
// Binary (Ruff, Ty, Uv/Yv)
// ============================================================

/// Поддерживаемые бинарные утилиты (паритет с enum Binary).
enum class Binary : uint8_t {
    Ruff,
    Ty,
    Uv,
    /// Алиас Yv для uv.
    Yv = Uv,
};

/// Человекочитаемое имя бинарника ("ruff", "ty", "uv").
std::string_view binary_name(Binary binary) noexcept;

/// Имя исполняемого файла с учётом платформы ("ruff" на Unix, "ruff.exe" на Windows).
/// При пустом аргументе `exe_suffix` платформы передаётся расширение хоста.
std::string binary_executable(Binary binary, std::string_view exe_suffix = {});

/// Префикс канонического URL релиза на GitHub.
std::string_view binary_github_url_prefix(Binary binary) noexcept;

/// Ограничения версий по умолчанию (аналог Binary::default_constraints).
yv::VersionSpecifiers default_constraints(Binary binary);

/// Суффикс зеркала Astral для бинарника (пустой для Uv).
std::string_view binary_mirror_suffix(Binary binary) noexcept;

// ============================================================
// ArchiveFormat и маппинг в SourceDistExtension
// ============================================================

enum class ArchiveFormat : uint8_t {
    Zip,
    TarGz,
};

/// Расширение архива ("zip" / "tar.gz").
std::string_view archive_format_extension(ArchiveFormat fmt) noexcept;

/// Преобразовать в yv::filename::SourceDistExtension (паритет с From<ArchiveFormat>).
yv::filename::SourceDistExtension to_source_dist_extension(ArchiveFormat fmt) noexcept;

/// Преобразовать из yv::filename::SourceDistExtension (опционально).
std::optional<ArchiveFormat> archive_format_from_source_dist(
    yv::filename::SourceDistExtension ext) noexcept;

/// В ArchFormat yv::extract::ArchiveFormat.
yv::extract::ArchiveFormat to_extract_archive_format(ArchiveFormat fmt) noexcept;

// ============================================================
// Ошибки (аналог Error в uv-bin-install)
// ============================================================

enum class ErrorKind : uint8_t {
    Download,
    Stream,
    UrlParse,
    Extract,
    BinaryNotFound,
    Io,
    Cache,
    Platform,
    ChecksumMismatch,
    RetriedError,
    ManifestFetch,
    ManifestParse,
    ManifestUtf8,
    NoMatchingVersion,
    NoVersionForPlatform,
    NoArtifactForPlatform,
    UnsupportedArchiveFormat,
    SystemTime,
};

/// Исключение операций загрузки/установки бинарника.
class BinInstallError : public std::runtime_error {
public:
    ErrorKind kind{ErrorKind::Io};
    std::string url;
    fs::path expected;
    uint32_t retries{0};
    double duration_secs{0.0};
    std::string detail;

    explicit BinInstallError(ErrorKind k, std::string message, std::string url_ = {},
                             fs::path expected_ = {}, std::string detail_ = {})
        : std::runtime_error(std::move(message))
        , kind(k)
        , url(std::move(url_))
        , expected(std::move(expected_))
        , detail(std::move(detail_)) {}

    /// Следует ли пробовать следующий URL при данной ошибке (аналог should_try_next_url).
    bool should_try_next_url() const noexcept;
};

// ============================================================
// BinVersion (Default, Latest, Pinned, Constraint)
// ============================================================

/// Выбор версии бинарника (аналог BinVersion).
class BinVersion {
public:
    enum class Kind : uint8_t {
        Default,
        Latest,
        Pinned,
        Constraint,
    };

    BinVersion() = default;

    static BinVersion make_default() { return BinVersion{}; }
    static BinVersion latest() {
        BinVersion v;
        v.kind_ = Kind::Latest;
        return v;
    }
    static BinVersion pinned(yv::Version version) {
        BinVersion v;
        v.kind_ = Kind::Pinned;
        v.version_ = std::move(version);
        return v;
    }
    static BinVersion constraint(yv::VersionSpecifiers specifiers) {
        BinVersion v;
        v.kind_ = Kind::Constraint;
        v.specifiers_ = std::move(specifiers);
        return v;
    }

    /// Разобрать строку (аналог FromStr для BinVersion):
    /// "latest" -> Latest; точная версия -> Pinned; иначе VersionSpecifiers -> Constraint.
    static BinVersion parse(std::string_view s);

    Kind kind() const noexcept { return kind_; }
    bool is_default() const noexcept { return kind_ == Kind::Default; }
    bool is_latest() const noexcept { return kind_ == Kind::Latest; }
    bool is_pinned() const noexcept { return kind_ == Kind::Pinned; }
    bool is_constraint() const noexcept { return kind_ == Kind::Constraint; }

    const std::optional<yv::Version>& pinned_version() const noexcept { return version_; }
    const std::optional<yv::VersionSpecifiers>& specifiers() const noexcept { return specifiers_; }

    std::string to_string() const;

    bool operator==(const BinVersion& other) const = default;

private:
    Kind kind_{Kind::Default};
    std::optional<yv::Version> version_;
    std::optional<yv::VersionSpecifiers> specifiers_;
};

// ============================================================
// Построение URL (GitHub + зеркало Astral)
// ============================================================

/// Упорядоченный список URL артефакта для версии, триплета платформы и формата архива.
/// При отсутствии пользовательского зеркала для Ruff/Ty сначала используется releases.astral.sh,
/// затем канонический GitHub; для Uv возвращается только канонический GitHub URL.
std::vector<yv::DisplaySafeUrl> download_urls_with_astral_mirror(
    Binary binary,
    std::string version,
    std::string_view platform,
    ArchiveFormat format,
    std::optional<std::string_view> astral_mirror_url);

/// Версия с чтением пользовательского зеркала Astral из окружения (UV_ASTRAL_MIRROR_URL / YV_ASTRAL_MIRROR_URL).
std::vector<yv::DisplaySafeUrl> download_urls(
    Binary binary,
    std::string version,
    std::string_view platform,
    ArchiveFormat format);

/// Тот же расчёт URL с типом yv::Version.
std::vector<yv::DisplaySafeUrl> download_urls(
    Binary binary,
    const yv::Version& version,
    std::string_view platform,
    ArchiveFormat format);

/// URL манифеста версий NDJSON (с кастомным зеркалом).
std::vector<yv::DisplaySafeUrl> manifest_urls_with_astral_mirror(
    Binary binary,
    std::optional<std::string_view> astral_mirror_url);

/// URL манифеста версий NDJSON (с чтением зеркала из окружения).
std::vector<yv::DisplaySafeUrl> manifest_urls(Binary binary);

/// Построить список зеркальных URL для канонического URL артефакта.
std::vector<yv::DisplaySafeUrl> mirror_urls_with_astral_mirror(
    Binary binary,
    const yv::DisplaySafeUrl& canonical_url,
    std::optional<std::string_view> astral_mirror_url);

/// Построить список зеркальных URL с чтением зеркала из окружения.
std::vector<yv::DisplaySafeUrl> mirror_urls(
    Binary binary,
    const yv::DisplaySafeUrl& canonical_url);

// ============================================================
// ResolvedVersion и модель манифеста NDJSON
// ============================================================

/// Информация об артефакте из манифеста версий (аналог BinArtifact).
struct BinArtifact {
    std::string platform;
    std::string url;
    std::string archive_format;
};

/// Запись о версии из манифеста NDJSON (аналог BinVersionInfo).
struct BinVersionInfo {
    yv::Version version;
    std::string date; // ISO-8601 timestamp (например, "2025-01-01T00:00:00Z")
    std::vector<BinArtifact> artifacts;
};

/// Разрешённая к установке версия бинарника (аналог ResolvedVersion).
struct ResolvedVersion {
    yv::Version version;
    std::string platform_name;
    std::vector<yv::DisplaySafeUrl> artifact_urls;
    ArchiveFormat archive_format{ArchiveFormat::TarGz};

    /// Построить ResolvedVersion для текущей платформы по конкретной версии.
    static ResolvedVersion from_version(Binary binary, yv::Version version);

    /// Построить для заданного триплета платформы (полезно для тестов и кросс-сценариев).
    static ResolvedVersion from_version_for_platform(Binary binary,
                                                     yv::Version version,
                                                     std::string_view platform_name,
                                                     ArchiveFormat format,
                                                     std::optional<std::string_view> astral_mirror_url = std::nullopt);
};

/// Разобрать одну строку NDJSON манифеста версий.
std::variant<BinVersionInfo, BinInstallError> parse_manifest_line(std::string_view line);

/// Проверить соответствие записи манифеста ограничениям, exclude_newer и платформе
/// (аналог check_version_match).
std::variant<std::optional<ResolvedVersion>, BinInstallError>
check_version_match(Binary binary,
                    const BinVersionInfo& version_info,
                    const std::optional<yv::VersionSpecifiers>& constraints,
                    const std::optional<std::string>& exclude_newer,
                    std::string_view platform_name,
                    std::optional<std::string_view> astral_mirror_url = std::nullopt);

// ============================================================
// Опции установки, прогресс-репортер и HTTP-клиент
// ============================================================

/// Интерфейс репортера прогресса загрузки (аналог Reporter).
class Reporter {
public:
    virtual ~Reporter() = default;
    virtual std::size_t on_download_start(std::string_view name,
                                          const yv::Version& version,
                                          std::optional<uint64_t> size) = 0;
    virtual void on_download_progress(std::size_t id, uint64_t inc) = 0;
    virtual void on_download_complete(std::size_t id) = 0;
};

/// Репортер по умолчанию (no-op).
class NoopReporter final : public Reporter {
public:
    std::size_t on_download_start(std::string_view, const yv::Version&, std::optional<uint64_t>) override {
        return 0;
    }
    void on_download_progress(std::size_t, uint64_t) override {}
    void on_download_complete(std::size_t) override {}
};

/// Опции установки бинарника (аналог BinInstallOptions / BinVersion + Cache + Reporter).
struct BinInstallOptions {
    Binary binary{Binary::Uv};

    /// Версия для установки (по умолчанию — default constraints, если не указано иное).
    BinVersion version{BinVersion::make_default()};

    /// Можно передать подготовленную ResolvedVersion (например, после манифеста или для локального теста).
    std::optional<ResolvedVersion> resolved;

    /// Платформа, по умолчанию — конфигурация хоста.
    std::optional<yv::platform::Platform> platform;

    /// Явное переопределение триплета cargo-dist (иначе вычисляется по платформе).
    std::optional<std::string> platform_name;

    /// Пользовательское зеркало Astral (перекрывает переменные окружения).
    std::optional<std::string> astral_mirror_url;

    /// Отсечение версий с датой новее указанной (ISO-8601).
    std::optional<std::string> exclude_newer;

    /// Ожидаемая SHA-256 контрольная сумма архива (hex, опционально).
    std::optional<std::string> expected_sha256;

    /// Прямой URL локального/удалённого архива (перекрывает download_urls, удобно для offline-тестов).
    std::optional<fs::path> local_archive_path;

    /// Лимит повторных попыток загрузки на один URL (по умолчанию 3).
    uint32_t max_retries{3};

    /// Таймаут HTTP-запроса в секундах (по умолчанию 300).
    long timeout_secs{300};

    /// Использовать ли локальный файловый путь как file:// URL (по умолчанию true).
    bool support_local_file_url{true};
};

// ============================================================
// Основные функции (аналог bin_install / bin_install_from_urls / find_or_install_binary)
// ============================================================

/// Вычислить путь к записи кэша для бинарника: <cache>/binaries-v1/<name>/<version>/<platform>/<exe>.
/// Также возвращает CacheEntry (каталог + файл).
yv::cache::CacheEntry binary_cache_entry(const yv::cache::Cache& cache,
                                         Binary binary,
                                         std::string_view version,
                                         std::string_view platform_name,
                                         std::string_view exe_suffix = {});

/// Низкоуровневая установка бинарника из упорядоченного списка URL с проверкой кэша,
/// блокировкой .lock, скачиванием, проверкой SHA-256 (если задана), распаковкой через yv-extract,
/// поиском бинарника в архиве, переносом в кэш и выставлением +x.
fs::path bin_install_from_urls(Binary binary,
                               std::string_view version,
                               const std::vector<yv::DisplaySafeUrl>& download_urls,
                               ArchiveFormat format,
                               std::string_view platform_name,
                               yv::cache::Cache& cache,
                               Reporter* reporter = nullptr,
                               std::optional<std::string_view> expected_sha256 = std::nullopt,
                               uint32_t max_retries = 3,
                               long timeout_secs = 300,
                               std::string_view exe_suffix = {});

/// Установить бинарник по заранее разрешённой ResolvedVersion.
fs::path bin_install(Binary binary,
                     const ResolvedVersion& resolved,
                     yv::cache::Cache& cache,
                     Reporter* reporter = nullptr,
                     std::optional<std::string_view> expected_sha256 = std::nullopt);

/// Установить бинарник по полным опциям (поддерживает pin-версию, кэш, локальный архив и т.д.).
/// Возвращает путь к исполняемому файлу в кэше.
fs::path bin_install(const BinInstallOptions& options, yv::cache::Cache& cache);

/// Найти уже установленный бинарник в кэше или установить его.
/// Для Default/Latest резолвит версию через NDJSON-манифест или локальный кэш.
fs::path find_or_install_binary(const BinInstallOptions& options, yv::cache::Cache& cache);

/// Поиск уже существующего бинарника в корзине Binaries кэша.
/// Если version не задана — возвращает самый свежий найденный вариант для бинарника.
std::optional<fs::path> find_installed_binary(const yv::cache::Cache& cache,
                                              Binary binary,
                                              std::optional<std::string_view> version = std::nullopt,
                                              std::optional<std::string_view> platform_name = std::nullopt);

/// Загрузка NDJSON манифеста и поиск подходящей версии (аналог find_matching_version).
ResolvedVersion find_matching_version(Binary binary,
                                      const std::optional<yv::VersionSpecifiers>& constraints,
                                      const std::optional<std::string>& exclude_newer,
                                      std::optional<std::string_view> astral_mirror_url = std::nullopt,
                                      long timeout_secs = 60);

/// Разобрать NDJSON-манифест в памяти (аналог fetch_and_find_matching_version без сети).
std::variant<ResolvedVersion, BinInstallError> resolve_version_from_manifest_content(
    Binary binary,
    std::string_view manifest_content,
    const std::optional<yv::VersionSpecifiers>& constraints,
    const std::optional<std::string>& exclude_newer,
    std::string_view platform_name,
    std::optional<std::string_view> astral_mirror_url = std::nullopt);

// ============================================================
// Вспомогательные сетевые / файловые операции
// ============================================================

/// Скачать URL через libcurl в локальный файл. Возвращает размер загруженных байт.
/// Бросает BinInstallError при сетевой или HTTP-ошибке.
uint64_t download_url_to_file(std::string_view url,
                              const fs::path& destination,
                              long timeout_secs = 300);

/// Скачать URL в память через libcurl (используется для манифестов NDJSON).
std::string download_url_to_string(std::string_view url, long timeout_secs = 60);

/// Проверить соответствие SHA-256 (поддерживает формат "sha256:<hex>" и просто hex).
bool verify_sha256(const fs::path& file_path,
                   std::string_view expected_sha256,
                   std::string* actual_hex_out = nullptr);

// ============================================================
// Совместимость со старыми функциями bin-install.hpp (без внешних оболочек)
// ============================================================

bool install_bin(const std::string& package, const std::string& venv_path);
bool uninstall_bin(const std::string& package, const std::string& venv_path);
std::vector<std::string> list_bins(const std::string& venv_path);
fs::path bin_dir(const std::string& venv_path);

} // namespace yv::bin_install
