#pragma once
// yv-requirements: унифицированная загрузка требований проекта
// (1:1 порт upstream crates/uv-requirements 0.14.0 + обратная совместимость).

#include "yv/configuration.hpp"
#include "yv/distribution_types.hpp"
#include "yv/normalize.hpp"
#include "yv/pep508.hpp"
#include "yv/requirements_txt.hpp"
#include "yv/scripts.hpp"
#include "yv/workspace.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv::requirements {

// ============================================================
// Обратная совместимость со старым API (tests/test_requirements.cpp)
// ============================================================

/// Одиночная строка требования из requirements.txt или pyproject.toml.
struct RequirementsEntry {
    std::string raw;
    std::string name;
    std::optional<std::string> version_spec;
    std::optional<std::string> marker;
    std::vector<std::string> extras;
    std::vector<std::string> hashes;
    bool editable{false};
    std::optional<std::string> path;
    std::optional<std::string> url;

    static std::optional<RequirementsEntry> parse(std::string_view line);
};

/// Разобранная спецификация требований (обратная совместимость).
struct RequirementsSpecification {
    std::vector<RequirementsEntry> requirements;
    std::vector<RequirementsEntry> constraints;
    std::vector<RequirementsEntry> overrides;

    static RequirementsSpecification from_file(const std::filesystem::path& path);
    static RequirementsSpecification from_toml(const std::string& content);
    static RequirementsSpecification from_requirements_txt(const std::string& content);

    bool empty() const {
        return requirements.empty() && constraints.empty() && overrides.empty();
    }
};

// ============================================================
// Вспомогательные функции парсинга строк (паритет с vv-requirements)
// ============================================================

/// Разобрать одну строку PEP 508 / direct URL требования.
std::optional<requirements_txt::RequirementsTxtRequirement> parse_requirement_line(
    std::string_view line,
    const std::filesystem::path& working_dir = {},
    bool editable = false);

/// Разобрать содержимое файла requirements.txt в список записей (без I/O).
std::vector<requirements_txt::RequirementEntry> parse_requirements_file(
    std::string_view content,
    const std::filesystem::path& working_dir = {});

// ============================================================
// RequirementsSource — источник требований (sources.rs)
// ============================================================

class RequirementsSource {
public:
    enum class Kind : std::uint8_t {
        Package,
        Editable,
        EditablePath,
        Pep723Script,
        Pep723Metadata,
        RequirementsTxt,
        Pyproject,
        SetupPy,
        SetupCfg,
        SetupPyAndCfg,
        Group,
        Extensionless,
        Stdin,
    };

    RequirementsSource() = default;

    static RequirementsSource package(requirements_txt::RequirementsTxtRequirement req);
    static RequirementsSource editable(requirements_txt::RequirementsTxtRequirement req);
    static RequirementsSource editable_path(std::filesystem::path path);
    static RequirementsSource pep723_script(std::filesystem::path path);
    static RequirementsSource pep723_metadata(yv::scripts::Pep723Metadata metadata);
    static RequirementsSource requirements_txt(std::filesystem::path path);
    static RequirementsSource pyproject(std::filesystem::path path);
    static RequirementsSource setup_py(std::filesystem::path path);
    static RequirementsSource setup_cfg(std::filesystem::path path);
    static RequirementsSource setup_py_and_cfg(std::filesystem::path path);
    static RequirementsSource group(std::filesystem::path pyproject_path, std::string group_name);
    static RequirementsSource extensionless(std::filesystem::path path);
    static RequirementsSource stdin_source();

    /// Определить тип источника по расширению/содержимому локального файла.
    static RequirementsSource from_path(const std::filesystem::path& path);

    /// Создать источник из аргумента CLI (файл, директория или строка требования).
    static RequirementsSource from_str(std::string_view input,
                                       const std::filesystem::path& working_dir = {});

    Kind kind() const noexcept { return kind_; }
    bool is_package() const noexcept { return kind_ == Kind::Package; }
    bool is_editable() const noexcept {
        return kind_ == Kind::Editable || kind_ == Kind::EditablePath;
    }
    bool is_file_based() const noexcept {
        return kind_ == Kind::RequirementsTxt || kind_ == Kind::Pyproject ||
               kind_ == Kind::SetupPy || kind_ == Kind::SetupCfg ||
               kind_ == Kind::SetupPyAndCfg || kind_ == Kind::Pep723Script ||
               kind_ == Kind::Extensionless;
    }

    const std::filesystem::path& path() const noexcept { return path_; }
    const std::string& group_name() const noexcept { return group_name_; }
    const std::optional<requirements_txt::RequirementsTxtRequirement>& requirement() const noexcept {
        return requirement_;
    }
    const std::optional<yv::scripts::Pep723Metadata>& pep723_metadata() const noexcept {
        return pep723_metadata_;
    }

    std::string display() const;
    std::string to_string() const { return display(); }

private:
    Kind kind_{Kind::Stdin};
    std::filesystem::path path_;
    std::string group_name_;
    std::optional<requirements_txt::RequirementsTxtRequirement> requirement_;
    std::optional<yv::scripts::Pep723Metadata> pep723_metadata_;
};

// ============================================================
// RequirementsOptions — опции агрегации требований
// ============================================================

struct RequirementsOptions {
    configuration::ExtrasSpecification extras;
    configuration::DependencyGroups groups;
    configuration::NoSources no_sources = configuration::NoSources::none();
    configuration::Constraints constraints;
    configuration::Overrides overrides;
    configuration::Excludes excludes;
    requirements_txt::PipOptions pip_options;
    bool allow_editable{true};

    bool operator==(const RequirementsOptions&) const = default;
};

// ============================================================
// Requirements — объединённая коллекция требований проекта
// ============================================================

class Requirements {
public:
    Requirements() = default;

    /// Объединить требования из всех источников с применением опций,
    /// ограничений (constraints), переопределений (overrides) и исключений (excludes).
    static Requirements from_sources(const std::vector<RequirementsSource>& sources,
                                     const RequirementsOptions& options = {});

    const std::vector<yv::dist::Requirement>& requirements() const noexcept { return requirements_; }
    const std::vector<yv::dist::Requirement>& constraints() const noexcept { return constraints_; }
    const std::vector<yv::dist::Requirement>& overrides() const noexcept { return overrides_; }
    const std::vector<requirements_txt::RequirementEntry>& entries() const noexcept { return entries_; }

    const std::optional<yv::PackageName>& project() const noexcept { return project_; }
    const std::optional<yv::workspace::Workspace>& workspace() const noexcept { return workspace_; }
    const requirements_txt::PipOptions& pip_options() const noexcept { return pip_options_; }

    std::size_t len() const noexcept { return requirements_.size(); }
    std::size_t size() const noexcept { return requirements_.size(); }
    bool is_empty() const noexcept { return requirements_.empty(); }

    std::vector<yv::dist::Requirement>& constraints_mut() noexcept { return constraints_; }
    std::vector<yv::dist::Requirement>& overrides_mut() noexcept { return overrides_; }
    std::optional<yv::PackageName>& project_mut() noexcept { return project_; }
    requirements_txt::PipOptions& pip_options_mut() noexcept { return pip_options_; }

private:
    std::vector<yv::dist::Requirement> requirements_;
    std::vector<yv::dist::Requirement> constraints_;
    std::vector<yv::dist::Requirement> overrides_;
    std::vector<requirements_txt::RequirementEntry> entries_;
    std::optional<yv::PackageName> project_;
    std::optional<yv::workspace::Workspace> workspace_;
    requirements_txt::PipOptions pip_options_;
};

} // namespace yv::requirements
