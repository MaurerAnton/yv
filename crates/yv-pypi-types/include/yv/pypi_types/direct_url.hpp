#pragma once

// yv-pypi-types: PEP 610 Direct URL, Scheme, ModuleName, BaseUrl, EntryPoint
// Пространство имён: yv::pypi

#include "yv/git_types.hpp"
#include "yv/pypi_types/hash.hpp"
#include "yv/redacted.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

namespace yv::pypi {

// ============================================================================
// Ошибки direct_url
// ============================================================================

struct DirectUrlError : std::runtime_error {
    enum class Kind : uint8_t {
        JsonParse,
        MissingField,
        InvalidFormat,
        InvalidUrl,
        UnsupportedVcs,
    };

    Kind kind{Kind::InvalidFormat};

    DirectUrlError(Kind k, const std::string& msg)
        : std::runtime_error(msg), kind(k) {}
};

// ============================================================================
// Scheme (sysconfig.get_paths())
// ============================================================================

/// Пути установки схемы Python (`sysconfig.get_paths()`).
struct Scheme {
    std::filesystem::path purelib;
    std::filesystem::path platlib;
    std::filesystem::path scripts;
    std::filesystem::path data;
    std::filesystem::path include;
    /// Псевдоним каталога заголовков (в pip/uv часто называется `headers`).
    std::filesystem::path headers;

    static Scheme from_json(const nlohmann::json& j);
    nlohmann::json to_json() const;

    bool operator==(const Scheme&) const = default;
};

// ============================================================================
// ModuleName (dotted Python module name)
// ============================================================================

struct ModuleNameParseError : std::runtime_error {
    enum class Kind : uint8_t { Empty, InvalidComponent };

    Kind kind{Kind::InvalidComponent};
    std::string component;
    std::string module;

    ModuleNameParseError(Kind k, const std::string& msg,
                         std::string comp = {}, std::string mod = {})
        : std::runtime_error(msg), kind(k),
          component(std::move(comp)), module(std::move(mod)) {}
};

/// Имя импортируемого модуля Python (последовательность идентификаторов через `.`).
class ModuleName {
public:
    ModuleName() = default;
    explicit ModuleName(std::string value) : value_(std::move(value)) {}

    static std::variant<ModuleName, ModuleNameParseError> try_parse(std::string_view s);
    static ModuleName parse(std::string_view s);
    static std::variant<ModuleName, ModuleNameParseError> from_components(
        const std::vector<std::string_view>& components);

    /// Префиксы модуля: `foo.bar.baz` -> `foo`, `foo.bar`, `foo.bar.baz`.
    std::vector<ModuleName> prefixes() const;

    const std::string& as_str() const noexcept { return value_; }
    std::string_view view() const noexcept { return value_; }
    std::string to_string() const { return value_; }

    bool empty() const noexcept { return value_.empty(); }

    bool operator==(const ModuleName&) const = default;
    std::strong_ordering operator<=>(const ModuleName&) const = default;

private:
    std::string value_;
};

// ============================================================================
// BaseUrl
// ============================================================================

/// Обёртка над `DisplaySafeUrl` с сериализацией внутреннего представления URL.
class BaseUrl {
public:
    BaseUrl() = default;
    explicit BaseUrl(DisplaySafeUrl url) : url_(std::move(url)) {}

    static std::variant<BaseUrl, std::string> try_parse(std::string_view s);
    static BaseUrl parse(std::string_view s);

    const DisplaySafeUrl& as_url() const noexcept { return url_; }
    std::string_view as_str() const noexcept { return url_.as_str(); }
    std::string to_string() const { return std::string(url_.as_str()); }

    static BaseUrl from_json(const nlohmann::json& j);
    nlohmann::json to_json() const;

    bool operator==(const BaseUrl& other) const noexcept {
        return url_.as_str() == other.url_.as_str();
    }

private:
    DisplaySafeUrl url_;
};

struct HashBaseUrl {
    std::size_t operator()(const BaseUrl& u) const noexcept {
        return std::hash<std::string_view>{}(u.as_str());
    }
};

// ============================================================================
// EntryPoint (entry_points.txt)
// ============================================================================

/// Описание точки входа пакета из `entry_points.txt`.
struct EntryPoint {
    std::string name;
    std::string value;
    std::string group;

    /// Проверка допустимости имени скрипта (Warehouse `[\w.-]+`, не целиком из точек).
    static bool is_valid_script_name(std::string_view name);

    /// Разбор содержимого `entry_points.txt` (секции `[group]` и строки `name = value`).
    static std::vector<EntryPoint> parse_entry_points_txt(std::string_view content);

    /// Форматирование списка точек входа в `entry_points.txt`.
    static std::string format_entry_points_txt(const std::vector<EntryPoint>& entry_points);

    bool operator==(const EntryPoint&) const = default;
};

// ============================================================================
// DirectUrl (PEP 610)
// ============================================================================

/// Вид VCS в direct_url.json.
enum class VcsKind : uint8_t {
    Git,
};

std::string_view to_string(VcsKind vcs);
std::optional<VcsKind> vcs_kind_from_str(std::string_view s);

/// Информация `dir_info` для локального каталога (PEP 610).
struct DirInfo {
    bool editable{false};
    std::optional<std::string> virtual_path;

    static DirInfo from_json(const nlohmann::json& j);
    nlohmann::json to_json() const;

    bool operator==(const DirInfo&) const = default;
};

/// Информация `archive_info` для архива (PEP 610).
struct ArchiveInfo {
    std::optional<std::string> hash;
    std::optional<Hashes> hashes;

    static ArchiveInfo from_json(const nlohmann::json& j);
    nlohmann::json to_json() const;

    bool operator==(const ArchiveInfo&) const = default;
};

/// Информация `vcs_info` для VCS-репозитория (PEP 610).
struct VcsInfo {
    VcsKind vcs{VcsKind::Git};
    std::optional<std::string> commit_id;
    std::optional<std::string> requested_revision;
    std::optional<bool> git_lfs;

    static VcsInfo from_json(const nlohmann::json& j);
    nlohmann::json to_json() const;

    bool operator==(const VcsInfo&) const = default;
};

/// Метаданные дистрибутива, установленного по прямому URL (PEP 610).
///
/// Поддерживает три формы:
/// - `LocalDirectory` (поля `dir_info`, `url`, опц. `subdirectory`);
/// - `ArchiveUrl` (поля `archive_info`, `url`, опц. `subdirectory`);
/// - `VcsUrl` (поля `vcs_info` с вложенным `url` + `vcs`, опц. `subdirectory`, `path`).
class DirectUrl {
public:
    enum class Kind : uint8_t {
        LocalDirectory,
        ArchiveUrl,
        VcsUrl,
    };

    Kind kind{Kind::LocalDirectory};

    DisplaySafeUrl url;
    std::optional<std::filesystem::path> subdirectory;
    std::optional<std::filesystem::path> path;

    // Заполнено для LocalDirectory
    DirInfo dir_info;
    // Заполнено для ArchiveUrl
    ArchiveInfo archive_info;
    // Заполнено для VcsUrl
    VcsInfo vcs_info;

    DirectUrl() = default;

    static DirectUrl local_directory(DisplaySafeUrl url,
                                     bool editable = false,
                                     std::optional<std::string> virtual_path = std::nullopt,
                                     std::optional<std::filesystem::path> subdirectory = std::nullopt);

    static DirectUrl archive_url(DisplaySafeUrl url,
                                 ArchiveInfo archive_info = {},
                                 std::optional<std::filesystem::path> subdirectory = std::nullopt);

    static DirectUrl vcs_url(DisplaySafeUrl url,
                             VcsInfo vcs_info,
                             std::optional<std::filesystem::path> subdirectory = std::nullopt,
                             std::optional<std::filesystem::path> path = std::nullopt);

    /// Построить `DirectUrl::VcsUrl` из `yv::git::GitUrl` (паритет с `From<&GitUrl>`).
    static DirectUrl from_git_url(const yv::git::GitUrl& git_url,
                                  std::optional<std::filesystem::path> subdirectory = std::nullopt);

    bool is_local_directory() const noexcept { return kind == Kind::LocalDirectory; }
    bool is_archive() const noexcept { return kind == Kind::ArchiveUrl; }
    bool is_vcs() const noexcept { return kind == Kind::VcsUrl; }

    /// Сериализовать в JSON-объект PEP 610 (учётные данные и VCS-префикс удаляются).
    nlohmann::json to_json() const;
    std::string to_string_json() const;

    /// Десериализовать из JSON-объекта PEP 610.
    static DirectUrl from_json(const nlohmann::json& j);
    static DirectUrl parse_json(std::string_view json_str);

    /// Прочитать `direct_url.json` из файла каталога `.dist-info`.
    static DirectUrl read_from_path(const std::filesystem::path& path);

    /// Собрать URL с фрагментом (как в `TryFrom<&DirectUrl> for Url`).
    std::string to_url_string() const;

    bool operator==(const DirectUrl& other) const = default;
};

} // namespace yv::pypi
