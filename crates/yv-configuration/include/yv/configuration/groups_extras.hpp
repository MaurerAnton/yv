#pragma once

// yv-configuration/groups_extras.hpp: TrustedHost, ProxyUrl, EnvFile, ExtrasSpecification,
// DependencyGroups, PackageNameSpecifier (паритет с uv-configuration).

#include "yv/configuration/options.hpp"
#include "yv/normalize.hpp"
#include "yv/redacted.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::configuration {

// ============================================================
// PackageNameSpecifier / PackageNameSpecifiers (name_specifiers.rs)
// ============================================================

struct PackageNameSpecifier {
    enum class Kind : std::uint8_t { All, None, Package };

    Kind kind{Kind::None};
    yv::PackageName package;

    static PackageNameSpecifier all() { return PackageNameSpecifier{Kind::All, {}}; }
    static PackageNameSpecifier none() { return PackageNameSpecifier{Kind::None, {}}; }
    static PackageNameSpecifier from_package(yv::PackageName name) {
        return PackageNameSpecifier{Kind::Package, std::move(name)};
    }

    /// Разбор спецификатора: `:all:`, `:none:` или имя пакета.
    static PackageNameSpecifier parse(std::string_view s);
    static std::optional<PackageNameSpecifier> try_parse(std::string_view s) noexcept;

    bool operator==(const PackageNameSpecifier&) const = default;
};

struct PackageNameSpecifiers {
    enum class Kind : std::uint8_t { All, None, Packages };

    Kind kind{Kind::None};
    std::vector<yv::PackageName> packages;

    static PackageNameSpecifiers all() { return PackageNameSpecifiers{Kind::All, {}}; }
    static PackageNameSpecifiers none() { return PackageNameSpecifiers{Kind::None, {}}; }
    /// Свёртка последовательности спецификаторов с учётом правил `:none:` / `:all:`.
    static PackageNameSpecifiers from_specifiers(
        const std::vector<PackageNameSpecifier>& specifiers);

    bool operator==(const PackageNameSpecifiers&) const = default;
};

// ============================================================
// TrustedHost (trusted_host.rs)
// ============================================================

struct TrustedHostError : std::runtime_error {
    enum class Kind : std::uint8_t { MissingHost, InvalidPort };
    Kind kind{Kind::MissingHost};
    std::string input;

    TrustedHostError(Kind k, std::string inp)
        : std::runtime_error(k == Kind::MissingHost
                                 ? ("missing host for `--trusted-host`: `" + inp + "`")
                                 : ("invalid port for `--trusted-host`: `" + inp + "`")),
          kind(k),
          input(std::move(inp)) {}
};

/// Спецификация хоста (wildcard или хост с опциональными scheme/port),
/// для которого не проверяются сертификаты при HTTPS-запросах.
struct TrustedHost {
    enum class Kind : std::uint8_t { Wildcard, Host };

    Kind kind{Kind::Host};
    std::optional<std::string> scheme;
    std::string host;
    std::optional<std::uint16_t> port;

    static TrustedHost wildcard() { return TrustedHost{Kind::Wildcard, {}, {}, {}}; }
    static TrustedHost make_host(std::optional<std::string> sch,
                                 std::string h,
                                 std::optional<std::uint16_t> p = std::nullopt) {
        return TrustedHost{Kind::Host, std::move(sch), std::move(h), p};
    }

    /// Разбор строки вида `*`, `example.com`, `https://example.com:8443`, `http://host:80/path`.
    static TrustedHost parse(std::string_view s);

    /// Проверить, соответствует ли URL этому trusted host.
    [[nodiscard]] bool matches(const yv::DisplaySafeUrl& url) const;
    [[nodiscard]] bool matches_parts(std::string_view url_scheme,
                                     std::string_view url_host,
                                     std::optional<std::uint16_t> url_port) const noexcept;

    [[nodiscard]] std::string to_string() const;

    bool operator==(const TrustedHost&) const = default;
};

// ============================================================
// ProxyUrl (proxy_url.rs)
// ============================================================

enum class ProxyUrlKind : std::uint8_t { Http, Https };

struct ProxyUrlError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct ProxyUrl {
    std::optional<std::string> http;
    std::optional<std::string> https;

    ProxyUrl() = default;
    explicit ProxyUrl(std::string url);
    ProxyUrl(std::optional<std::string> http_url, std::optional<std::string> https_url)
        : http(std::move(http_url)), https(std::move(https_url)) {}

    static ProxyUrl parse(std::string_view url);

    /// Получить прокси-URL для конкретной схемы (если задан).
    [[nodiscard]] std::optional<std::string> for_kind(ProxyUrlKind kind) const noexcept;
    [[nodiscard]] bool is_none() const noexcept { return !http && !https; }

    bool operator==(const ProxyUrl&) const = default;
};

// ============================================================
// EnvFile — пути к .env файлам + парсер .env (env_file.rs)
// ============================================================

struct EnvFile {
    /// Обратная совместимость со старым `std::optional<std::string> path`.
    std::optional<std::string> path;

    /// Полный список путей в порядке конфигурации.
    std::vector<std::filesystem::path> paths;

    EnvFile() = default;
    explicit EnvFile(std::string p);

    /// Разобрать аргументы CLI `--env-file` (с учётом пробелов и `\`-экранирования)
    /// и флага `--no-env-file`.
    static EnvFile from_args(const std::vector<std::string>& env_files, bool no_env_file);

    [[nodiscard]] const std::vector<std::filesystem::path>& as_slice() const noexcept {
        return paths;
    }
    [[nodiscard]] bool is_empty() const noexcept { return paths.empty(); }

    /// Прочитать и распарсить один `.env`-файл в набор переменных окружения.
    static std::map<std::string, std::string> parse_file(
        const std::filesystem::path& file_path,
        const std::map<std::string, std::string>& base_env = {});

    /// Распарсить содержимое `.env`-файла: поддерживаются `export`, комментарии,
    /// одинарные/двойные кавычки и раскрытие переменных `$VAR` / `${VAR}`.
    static std::map<std::string, std::string> parse_dotenv(
        std::string_view content,
        const std::map<std::string, std::string>& base_env = {});

    bool operator==(const EnvFile&) const = default;
};

// ============================================================
// IncludeExtras / ExtrasSpecificationHistory / ExtrasSpecification (extras.rs)
// ============================================================

struct IncludeExtras {
    enum class Kind : std::uint8_t { All, Some };

    Kind kind{Kind::Some};
    std::vector<yv::ExtraName> extras;

    static IncludeExtras all() { return IncludeExtras{Kind::All, {}}; }
    static IncludeExtras some(std::vector<yv::ExtraName> list) {
        return IncludeExtras{Kind::Some, std::move(list)};
    }

    [[nodiscard]] bool contains(const yv::ExtraName& extra) const noexcept;
    [[nodiscard]] bool is_empty() const noexcept {
        return kind == Kind::Some && extras.empty();
    }
    bool operator==(const IncludeExtras&) const = default;
};

struct ExtrasSpecificationHistory {
    std::vector<yv::ExtraName> extra;
    std::vector<yv::ExtraName> only_extra;
    std::vector<yv::ExtraName> no_extra;
    bool all_extras = false;
    bool no_default_extras = false;
    yv::DefaultExtras defaults;

    /// Список CLI-флагов для диагностики (паритет с `as_flags_pretty`).
    [[nodiscard]] std::vector<std::string> as_flags_pretty() const;
};

class ExtrasSpecification {
public:
    ExtrasSpecification() = default;

    /// Создать из аргументов CLI.
    static ExtrasSpecification from_args(std::vector<yv::ExtraName> extra,
                                         std::vector<yv::ExtraName> no_extra,
                                         bool no_default_extras,
                                         std::vector<yv::ExtraName> only_extra,
                                         bool all_extras);

    static ExtrasSpecification from_extra(std::vector<yv::ExtraName> extra);
    static ExtrasSpecification from_all_extras();

    /// Применить набор extras по умолчанию к базовой спецификации.
    [[nodiscard]] ExtrasSpecification with_defaults(const yv::DefaultExtras& defaults) const;

    /// Включены ли обычные (prod) зависимости проекта.
    [[nodiscard]] bool prod() const noexcept { return !only_extras_; }
    [[nodiscard]] bool contains(const yv::ExtraName& extra) const noexcept;
    [[nodiscard]] std::vector<yv::ExtraName> extra_names(
        const std::vector<yv::ExtraName>& all_names) const;
    [[nodiscard]] std::vector<yv::ExtraName> explicit_names() const;
    [[nodiscard]] bool is_empty() const noexcept;
    [[nodiscard]] const ExtrasSpecificationHistory& history() const noexcept { return history_; }
    [[nodiscard]] const IncludeExtras& include() const noexcept { return include_; }
    [[nodiscard]] const std::vector<yv::ExtraName>& exclude() const noexcept { return exclude_; }

    bool operator==(const ExtrasSpecification&) const = default;

private:
    static ExtrasSpecification from_history(ExtrasSpecificationHistory history);

    IncludeExtras include_{};
    std::vector<yv::ExtraName> exclude_{};
    bool only_extras_{false};
    ExtrasSpecificationHistory history_{};
};

// ============================================================
// IncludeGroups / DependencyGroupsHistory / DependencyGroups (dependency_groups.rs)
// ============================================================

struct IncludeGroups {
    enum class Kind : std::uint8_t { All, Some };

    Kind kind{Kind::Some};
    std::vector<yv::GroupName> groups;

    static IncludeGroups all() { return IncludeGroups{Kind::All, {}}; }
    static IncludeGroups some(std::vector<yv::GroupName> list) {
        return IncludeGroups{Kind::Some, std::move(list)};
    }

    [[nodiscard]] bool contains(const yv::GroupName& group) const noexcept;
    [[nodiscard]] bool is_empty() const noexcept {
        return kind == Kind::Some && groups.empty();
    }
    bool operator==(const IncludeGroups&) const = default;
};

struct DependencyGroupsHistory {
    std::optional<DevMode> dev_mode;
    std::vector<yv::GroupName> group;
    std::vector<yv::GroupName> only_group;
    std::vector<yv::GroupName> no_group;
    bool all_groups = false;
    bool no_default_groups = false;
    yv::DefaultGroups defaults;

    [[nodiscard]] std::vector<std::string> as_flags_pretty() const;
};

class DependencyGroups {
public:
    DependencyGroups() = default;

    static DependencyGroups from_args(std::optional<DevMode> dev_mode,
                                      std::vector<yv::GroupName> group,
                                      std::vector<yv::GroupName> no_group,
                                      bool no_default_groups,
                                      std::vector<yv::GroupName> only_group,
                                      bool all_groups);
    static DependencyGroups from_dev_mode(DevMode dev_mode);
    static DependencyGroups from_group(yv::GroupName group);
    static DependencyGroups from_all_groups();

    [[nodiscard]] DependencyGroups with_defaults(const yv::DefaultGroups& defaults) const;

    /// Включены ли prod-зависимости (не передан ли `--only-group`).
    [[nodiscard]] bool prod() const noexcept { return !only_groups_; }
    [[nodiscard]] bool contains(const yv::GroupName& group) const noexcept;
    [[nodiscard]] bool contains_because_default(const yv::GroupName& group) const noexcept;
    [[nodiscard]] std::vector<yv::GroupName> group_names(
        const std::vector<yv::GroupName>& all_names) const;
    [[nodiscard]] std::vector<yv::GroupName> explicit_names() const;
    [[nodiscard]] const DependencyGroupsHistory& history() const noexcept { return history_; }
    [[nodiscard]] const IncludeGroups& include() const noexcept { return include_; }
    [[nodiscard]] const std::vector<yv::GroupName>& exclude() const noexcept { return exclude_; }

    bool operator==(const DependencyGroups&) const = default;

private:
    static DependencyGroups from_history(DependencyGroupsHistory history);

    IncludeGroups include_{};
    std::vector<yv::GroupName> exclude_{};
    bool only_groups_{false};
    DependencyGroupsHistory history_{};
};

} // namespace yv::configuration
