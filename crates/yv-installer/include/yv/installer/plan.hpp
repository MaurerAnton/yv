#pragma once

// yv-installer/plan.hpp: построение плана установки/переустановки/удаления.
// Паритет с uv-installer/src/plan.rs (Plan, PackageChanges) + сохранение
// обратной совместимости со старым InstallPlan и Planner::plan.
// Пространство имён: yv::installer

#include "yv/cache.hpp"
#include "yv/cache_info.hpp"
#include "yv/configuration.hpp"
#include "yv/distribution_types.hpp"
#include "yv/installer/site_packages.hpp"
#include "yv/types.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace yv::installer {

// ============================================================================
// Обратная совместимость: InstallStrategy, InstallPlan, Planner::plan
// ============================================================================

enum class InstallStrategy {
    OnlyRequired,
    All,
};

struct InstallPlan {
    std::vector<std::string> to_install;
    std::vector<std::string> to_uninstall;
    std::vector<std::string> to_reinstall;

    bool empty() const noexcept {
        return to_install.empty() && to_uninstall.empty() && to_reinstall.empty();
    }
};

// ============================================================================
// Plan — минимальный дифф установки (паритет с uv-installer::Plan / PackageChanges)
// ============================================================================

struct Plan {
    /// Дистрибутивы, отсутствующие в окружении, но готовые в локальном кэше.
    std::vector<yv::dist::CachedDist> cached;

    /// Дистрибутивы, требующие загрузки/сборки из источника (не в кэше).
    std::vector<yv::dist::Dist> remote;

    /// Установленные дистрибутивы, которые будут удалены и установлены заново.
    std::vector<yv::dist::InstalledDist> reinstalls;

    /// Установленные дистрибутивы, не нужные для текущего разрешения (sync).
    std::vector<yv::dist::InstalledDist> extraneous;

    /// Нет ли изменений в окружении.
    bool no_changes() const noexcept {
        return cached.empty() && remote.empty() && reinstalls.empty() &&
               extraneous.empty();
    }
    bool is_empty() const noexcept { return no_changes(); }

    std::size_t total_packages() const noexcept {
        return cached.size() + remote.size() + reinstalls.size() + extraneous.size();
    }

    /// Разделить план на две фазы (аналог PackageChanges::partition в plan.rs).
    /// Первая часть: кэшированные, удаляемые, а также remote, удовлетворяющие предикату.
    /// Вторая часть: оставшиеся remote и связанные с ними reinstalls.
    std::pair<Plan, Plan> partition(
        const std::function<bool(const yv::PackageName&)>& predicate) const;
};

// ============================================================================
// Planner
// ============================================================================

class Planner {
public:
    /// Полный планировщик установки (паритет с uv-installer::Planner::build).
    /// Вычисляет минимальный дифф между `desired_resolution` и `site_packages`:
    /// - что уже кэшировано (`cached`);
    /// - что нужно загрузить/собрать (`remote`);
    /// - что переустановить (`reinstalls`);
    /// - что лишнее удалить (`extraneous`).
    static Plan build(const yv::dist::Resolution& desired_resolution,
                      const SitePackages& site_packages,
                      const yv::configuration::Reinstall& reinstall =
                          yv::configuration::Reinstall::none(),
                      const yv::configuration::BuildOptions& no_binary =
                          yv::configuration::BuildOptions{},
                      const yv::cache::Cache* cache = nullptr,
                      yv::types::HashStrategy hash_policy =
                          yv::types::HashStrategy::None);

    /// Планирование по списку ResolvedDist (удобный оверлоад).
    static Plan build(const std::vector<yv::dist::ResolvedDist>& desired_distributions,
                      const SitePackages& site_packages,
                      const yv::configuration::Reinstall& reinstall =
                          yv::configuration::Reinstall::none(),
                      const yv::configuration::BuildOptions& no_binary =
                          yv::configuration::BuildOptions{},
                      const yv::cache::Cache* cache = nullptr,
                      yv::types::HashStrategy hash_policy =
                          yv::types::HashStrategy::None);

    // --- Обратная совместимость со старым API (tests/test_installer.cpp) ---

    static InstallPlan plan(const SitePackages& current,
                            const std::vector<std::string>& requirements,
                            InstallStrategy strategy = InstallStrategy::OnlyRequired);

    static std::vector<std::string> compute_changes(
        const SitePackages& current,
        const std::vector<std::string>& requirements);
};

} // namespace yv::installer
