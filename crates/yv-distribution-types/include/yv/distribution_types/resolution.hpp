#pragma once

// yv-distribution-types: настройки сборки, метаданные разрешения, RequiresPython,
// источники требований, Resolution и Diagnostic (порт uv-distribution-types).

#include "yv/distribution_types/dist.hpp"
#include "yv/distribution_types/id.hpp"
#include "yv/distribution_types/index.hpp"
#include "yv/distribution_types/installed.hpp"
#include "yv/errors.hpp"
#include "yv/git_types.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/redacted.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace yv::dist {

// ============================================================
// ConfigSettings — PEP 517 config_settings (--config-settings)
// ============================================================

class ConfigSettings {
public:
    using Map = std::map<std::string, std::vector<std::string>>;

    ConfigSettings() = default;

    /// Добавить пару `key=value` (повторные значения накапливаются в список).
    void insert(std::string key, std::string value);
    void set(std::string key, std::vector<std::string> values);

    bool is_empty() const noexcept { return settings_.empty(); }
    std::size_t size() const noexcept { return settings_.size(); }
    bool contains(const std::string& key) const { return settings_.contains(key); }

    /// Получить значения по ключу (пустой вектор, если ключа нет).
    const std::vector<std::string>& get(const std::string& key) const;
    std::optional<std::string> get_last(const std::string& key) const;

    const Map& map() const noexcept { return settings_; }
    auto begin() const { return settings_.begin(); }
    auto end() const { return settings_.end(); }

    /// Разобрать строку `--config-settings key=value` (без префикса флага).
    static ConfigSettings parse_arg(std::string_view key_value);

    /// Разобрать глобальный JSON-объект настроек `{"key": ["v1"]}`.
    static ConfigSettings from_json(const std::string& json_str);

    /// Сериализовать в JSON (`{"key": ["v1", "v2"]}`).
    std::string to_json() const;

    bool operator==(const ConfigSettings&) const = default;
    bool operator!=(const ConfigSettings&) const = default;

private:
    Map settings_;
};

// ============================================================
// BuildInfo — сведения о сборочном бэкенде пакета
// ============================================================

struct BuildInfo {
    std::string backend;                     // "hatchling", "setuptools", etc.
    std::vector<std::string> requires_dist;  // build dependencies (PEP 518)
    ConfigSettings config_settings;

    bool operator==(const BuildInfo&) const = default;
};

// ============================================================
// RequiresPython — требование версии Python (PEP 345/440)
// ============================================================

class RequiresPython {
public:
    RequiresPython() = default;
    explicit RequiresPython(std::string spec);
    explicit RequiresPython(yv::VersionSpecifiers spec);

    /// Разбор строки требует-Python; пустая/отсутствующая строка допустима.
    static std::optional<RequiresPython> try_from_str(std::string_view s);

    const yv::VersionSpecifiers& spec() const noexcept { return spec_; }
    const std::string& spec_string() const noexcept { return spec_raw_; }
    bool is_empty() const noexcept { return spec_.is_empty(); }

    /// Нижняя граница допустимых версий Python (для выбора интерпретатора).
    std::optional<yv::Version> lower_bound() const;

    /// Алгебраическое представление в виде множества диапазонов версий.
    yv::VersionRanges range() const;

    /// Проверка вхождения wrt другого RequiresPython (subset).
    bool is_contained_by(const RequiresPython& other) const;

    /// Пересечение двух RequiresPython (сужение).
    RequiresPython narrow(const RequiresPython& other) const;

    /// Упрощение спецификаторов (приведение к каноническому виду).
    RequiresPython simplify() const;

    /// Маркерное дерево PEP 508: `python_full_version <op> <ver>`.
    yv::MarkerTree marker_tree() const;

    /// Совместимость со старым API: проверить конкретную версию Python.
    bool is_satisfied_by(std::string_view python_version) const;
    bool is_satisfied_by(const yv::Version& python_version) const;

    std::string to_string() const { return spec_raw_; }

    auto operator<=>(const RequiresPython&) const = default;
    bool operator==(const RequiresPython&) const = default;

private:
    yv::VersionSpecifiers spec_;
    std::string spec_raw_;
};

// ============================================================
// RequirementSource — источник PEP 508 требования
// ============================================================

struct RequirementSourceRegistry {
    std::optional<IndexName> index;
    std::string source;

    bool operator==(const RequirementSourceRegistry&) const = default;
};

struct RequirementSourceUrl {
    std::string url;
    std::optional<std::string> subdirectory;

    bool operator==(const RequirementSourceUrl&) const = default;
};

struct RequirementSourceGit {
    yv::git::GitUrl url;
    std::optional<std::string> subdirectory;

    bool operator==(const RequirementSourceGit&) const = default;
};

struct RequirementSourcePath {
    std::filesystem::path path_value;
    std::optional<std::string> subdirectory;
    bool editable{false};
    bool is_directory{false};

    bool operator==(const RequirementSourcePath&) const = default;
};

class RequirementSource {
public:
    enum class Kind : std::uint8_t {
        Registry,
        Url,
        Git,
        Path,
        Directory,
    };

    RequirementSource() : kind_(Kind::Registry), data_(RequirementSourceRegistry{}) {}

    static RequirementSource registry(std::string source = "",
                                      std::optional<IndexName> index = std::nullopt);
    static RequirementSource url(std::string url,
                                 std::optional<std::string> subdirectory = std::nullopt);
    static RequirementSource git(yv::git::GitUrl url,
                                 std::optional<std::string> subdirectory = std::nullopt);
    static RequirementSource path(std::filesystem::path path,
                                  std::optional<std::string> subdirectory = std::nullopt);
    static RequirementSource directory(std::filesystem::path path,
                                       bool editable = false,
                                       std::optional<std::string> subdirectory = std::nullopt);

    Kind kind() const noexcept { return kind_; }
    bool is_registry() const noexcept { return kind_ == Kind::Registry; }
    bool is_url() const noexcept { return kind_ == Kind::Url; }
    bool is_git() const noexcept { return kind_ == Kind::Git; }
    bool is_path() const noexcept { return kind_ == Kind::Path; }
    bool is_directory() const noexcept { return kind_ == Kind::Directory; }

    std::optional<RequirementSourceRegistry> as_registry() const;
    std::optional<RequirementSourceUrl> as_url() const;
    std::optional<RequirementSourceGit> as_git() const;
    std::optional<RequirementSourcePath> as_path() const;

    bool is_editable() const noexcept;
    std::optional<std::string> subdirectory() const;

    std::string to_string() const;
    bool operator==(const RequirementSource&) const = default;

private:
    Kind kind_;
    std::variant<RequirementSourceRegistry, RequirementSourceUrl,
                 RequirementSourceGit, RequirementSourcePath> data_;
};

// ============================================================
// Requirement — PEP 508 требование с источником
// ============================================================

struct Requirement {
    yv::Requirement requirement;
    RequirementSource source;
    /// Оригинальная строка требования (если известна).
    std::string raw_str;

    Requirement() = default;
    Requirement(yv::Requirement req, RequirementSource src = RequirementSource{},
                std::string raw = "")
        : requirement(std::move(req)), source(std::move(src)), raw_str(std::move(raw)) {}

    const std::string& name() const noexcept { return requirement.name; }
    const std::optional<yv::VersionSpecifiers>& version_spec() const noexcept {
        return requirement.version_spec;
    }

    std::string to_string() const;
    bool operator==(const Requirement&) const = default;
};

// ============================================================
// DependencyMetadata — метаданные зависимостей пакета
// ============================================================

struct DependencyMetadata {
    std::string name;
    yv::Version version;
    std::vector<Requirement> requires_dist;
    std::vector<yv::ExtraName> provides_extras;
    RequiresPython requires_python;
    std::vector<std::string> lower;
    std::vector<std::string> files;
    std::optional<yv::pypi::DirectUrl> direct_url;

    bool operator==(const DependencyMetadata&) const = default;
};

// ============================================================
// Resolution — разрешённый граф пакетов
// ============================================================

class Resolution {
public:
    Resolution() = default;

    /// Добавить пакет с дистрибутивом (совместимость со старым API).
    void add_package(PackageId id, Dist dist);

    /// Добавить требование/пакет в граф разрешения.
    void add_requirement(const Requirement& req);
    void add_distribution(PackageId id, ResolvedDist dist);
    void add_distribution(PackageId id, Dist dist);

    std::size_t size() const noexcept { return packages_.size(); }
    std::size_t len() const noexcept { return packages_.size(); }
    bool is_empty() const noexcept { return packages_.empty(); }

    bool contains(const PackageId& id) const;
    const Dist& get(const PackageId& id) const;
    const ResolvedDist& resolved(const PackageId& id) const;

    const std::vector<Requirement>& requirements() const noexcept { return requirements_; }
    std::vector<ResolvedDist> distributions() const;

    const std::map<PackageId, Dist>& packages() const noexcept { return packages_; }
    const std::map<PackageId, ResolvedDist>& resolved_map() const noexcept { return resolved_; }

    auto begin() const { return packages_.begin(); }
    auto end() const { return packages_.end(); }

private:
    std::map<PackageId, Dist> packages_;
    std::map<PackageId, ResolvedDist> resolved_;
    std::vector<Requirement> requirements_;
};

// ============================================================
// Diagnostic — псевдоним/обёртка совместимости с uv::Diagnostic
// ============================================================

using Diagnostic = yv::Diagnostic;

} // namespace yv::dist
