#pragma once

// yv-installer/site_packages.hpp: индекс установленных пакетов окружения,
// проверка удовлетворённости требований и диагностика (pip check).
// Паритет с uv-installer/src/site_packages.rs и satisfies.rs.
// Пространство имён: yv::installer

#include "yv/configuration.hpp"
#include "yv/distribution_types.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/pypi_types.hpp"
#include "yv/types.hpp"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace yv::installer {

namespace fs = std::filesystem;

// ============================================================================
// SatisfiesResult — результат проверки удовлетворённости требований
// ============================================================================

struct SatisfiesResult {
    enum class Kind : std::uint8_t {
        Fresh,
        Unsatisfied,
    };

    Kind kind{Kind::Fresh};
    bool satisfied{true};
    std::vector<std::string> missing;
    std::vector<std::string> conflicts;
    std::vector<std::string> to_reinstall;
    std::string reason;

    static SatisfiesResult fresh() {
        SatisfiesResult r;
        r.kind = Kind::Fresh;
        r.satisfied = true;
        return r;
    }

    static SatisfiesResult unsatisfied(std::string why) {
        SatisfiesResult r;
        r.kind = Kind::Unsatisfied;
        r.satisfied = false;
        r.reason = std::move(why);
        return r;
    }

    bool is_fresh() const noexcept {
        return kind == Kind::Fresh && satisfied;
    }
    bool is_unsatisfied() const noexcept {
        return kind == Kind::Unsatisfied || !satisfied;
    }
};

// ============================================================================
// SitePackagesDiagnostic — диагностические сообщения `uv pip check` / `pip check`
// ============================================================================

struct SitePackagesDiagnostic {
    enum class Kind : std::uint8_t {
        DuplicatePackage,
        MetadataUnavailable,
        IncompatiblePythonVersion,
        IncompatiblePlatform,
        TagsUnavailable,
        MissingDependency,
        IncompatibleDependency,
    };

    Kind kind{Kind::MissingDependency};
    std::string package;
    std::string version;
    std::string requirement;
    std::string installed_version;
    std::string requires_python;
    std::string detail;
    std::vector<std::string> paths;

    /// Отформатировать диагностику в человекочитаемое сообщение стиля `pip check`.
    std::string to_string() const;
};

// ============================================================================
// SitePackages — реестр установленных дистрибутивов в окружении
// ============================================================================

class SitePackages : public yv::types::InstalledPackagesProvider {
public:
    SitePackages() = default;
    explicit SitePackages(const fs::path& site_packages_or_venv);
    explicit SitePackages(const yv::python::Interpreter& interpreter);

    /// Просканировать виртуальное окружение (или каталог site-packages) и построить индекс.
    /// Поддерживает `.dist-info`, `.egg-info` (каталоги и файлы), `.egg-link`, `.pth` editable.
    static SitePackages from_environment(const fs::path& venv_or_site_packages);

    /// Просканировать каталог site-packages напрямую.
    static SitePackages from_site_packages_dir(const fs::path& site_packages_dir);

    // --- Реализация InstalledPackagesProvider ---

    std::vector<yv::dist::InstalledDist> iter() const override;
    std::vector<yv::dist::InstalledDist> get_packages(
        const yv::PackageName& name) const override;
    std::vector<yv::dist::InstalledDist> get_packages(std::string_view name) const;
    bool is_empty() const override;

    /// Найти установленные редактируемые/URL дистрибутивы по URL.
    std::vector<yv::dist::InstalledDist> get_urls(const yv::DisplaySafeUrl& url) const;
    std::vector<yv::dist::InstalledDist> get_urls(std::string_view url) const;

    // --- Совместимость со старым API ---

    bool has_package(const std::string& name) const;
    std::optional<std::string> get_version(const std::string& name) const;
    void add_package(const std::string& name,
                     const std::string& version,
                     const std::string& dist_info_path);
    void remove_package(const std::string& name);
    std::vector<std::string> all_packages() const;

    std::size_t len() const noexcept { return distributions_.size(); }
    std::size_t size() const noexcept { return distributions_.size(); }

    const fs::path& site_packages_dir() const noexcept { return site_packages_dir_; }
    const std::vector<yv::dist::InstalledDist>& distributions() const noexcept {
        return distributions_;
    }

    // --- Проверка требований и диагностика ---

    /// Проверить, установлены ли все требования и ограничения в окружении.
    SatisfiesResult satisfies(const std::vector<std::string>& requirements,
                              const std::vector<std::string>& constraints = {},
                              const yv::MarkerEnvironment* markers = nullptr) const;

    /// Проверить удовлетворённость с уже разобранными требованиями.
    SatisfiesResult satisfies_parsed(const std::vector<yv::Requirement>& requirements,
                                     const std::vector<yv::Requirement>& constraints = {},
                                     const yv::MarkerEnvironment* markers = nullptr) const;

    /// Полная проверка согласованности окружения (аналог `pip check` / `uv pip check`).
    /// Обнаруживает дубли пакетов, отсутствующие зависимости, несовместимые версии
    /// и неподходящий Requires-Python.
    std::vector<SitePackagesDiagnostic> diagnostics(
        const yv::MarkerEnvironment& env) const;

private:
    struct Entry {
        yv::dist::InstalledDist dist;
        std::optional<yv::pypi::CoreMetadata> metadata;
        bool removed{false};
    };

    std::size_t index_distribution(yv::dist::InstalledDist dist,
                                   std::optional<yv::pypi::CoreMetadata> metadata = std::nullopt);
    void rebuild_name_index();
    static fs::path resolve_site_packages_dir(const fs::path& dir_or_venv);
    static void scan_directory(const fs::path& sp_dir, SitePackages& out);
    static std::optional<yv::pypi::CoreMetadata> read_core_metadata(const fs::path& path);

    fs::path site_packages_dir_;
    std::vector<std::optional<Entry>> entries_;
    std::vector<yv::dist::InstalledDist> distributions_;
    std::unordered_map<std::string, std::vector<std::size_t>> by_name_;
    std::unordered_map<std::string, std::vector<std::size_t>> by_url_;
};

} // namespace yv::installer
