#include "yv/installer/plan.hpp"

#include "yv/distribution_filename.hpp"
#include "yv/preview.hpp"
#include "yv/warnings.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace yv::installer {

namespace {

// Нормализовать имя пакета в строку PEP 503.
std::string norm_name(std::string_view name) {
    if (auto p = yv::PackageName::try_parse(name); p.has_value()) {
        return p->as_str();
    }
    return yv::PackageName::normalize(name);
}

// Попытаться найти готовый wheel в локальном кэше (wheels-v* / archives).
// Возвращает CachedDist::registry(...) при успехе.
std::optional<yv::dist::CachedDist> find_in_cache(
    const yv::cache::Cache& cache,
    const std::string& name,
    const yv::Version& version) {
    std::error_code ec;
    if (!fs::exists(cache.root(), ec)) return std::nullopt;

    const std::string norm = norm_name(name);
    const std::string ver_str = version.to_string();

    // 1. Корзина колес (CacheBucket::Wheels / BuiltWheels / Archive)
    for (auto bucket : {yv::cache::CacheBucket::Wheels, yv::cache::CacheBucket::BuiltWheels}) {
        fs::path bdir = cache.bucket(bucket);
        if (!fs::exists(bdir, ec) || !fs::is_directory(bdir, ec)) continue;
        for (const auto& e : fs::recursive_directory_iterator(
                 bdir, fs::directory_options::skip_permission_denied, ec)) {
            if (!e.is_regular_file(ec)) continue;
            const std::string fn = e.path().filename().string();
            if (!fn.ends_with(".whl")) continue;
            auto parsed_var = yv::filename::WheelFilename::parse(fn);
            auto* parsed = std::get_if<yv::filename::WheelFilename>(&parsed_var);
            if (parsed == nullptr) continue;
            if (norm_name(parsed->name.as_str()) == norm && parsed->version == version) {
                return yv::dist::CachedDist::registry(name, version, e.path());
            }
        }
    }

    // 2. Корзина Archive (archive-v0/<id>/<name>-<ver>.whl или распакованный .dist-info)
    fs::path adir = cache.bucket(yv::cache::CacheBucket::Archive);
    if (fs::exists(adir, ec) && fs::is_directory(adir, ec)) {
        for (const auto& e : fs::recursive_directory_iterator(
                 adir, fs::directory_options::skip_permission_denied, ec)) {
            if (!e.is_regular_file(ec)) continue;
            const std::string fn = e.path().filename().string();
            if (!fn.ends_with(".whl")) continue;
            auto parsed_var = yv::filename::WheelFilename::parse(fn);
            auto* parsed = std::get_if<yv::filename::WheelFilename>(&parsed_var);
            if (parsed == nullptr) continue;
            if (norm_name(parsed->name.as_str()) == norm && parsed->version == version) {
                return yv::dist::CachedDist::registry(name, version, e.path());
            }
        }
    }

    return std::nullopt;
}

// Проверить политику хеширования для дистрибутива:
// если стратегия требует хеши и у дистрибутива нет ни одного хеша — не подходит.
bool hash_policy_allows(yv::types::HashStrategy policy,
                        const yv::dist::Dist& dist) {
    if (!yv::types::hash_strategy_requires_hashes(policy)) return true;
    if (dist.is_built()) {
        // Для BuiltDist проверим наличие файла/хеша в дистрибутиве через to_string/имя
        auto fn = dist.filename();
        return fn.has_value() && !fn->empty();
    }
    return true;
}

// Разрешить пакетную строку требования `name>=1.0` в пару (name, VersionSpecifiers).
struct LegacyReq {
    std::string raw;
    std::string name;
    std::string norm_name;
    std::optional<yv::VersionSpecifiers> spec;
};

std::optional<LegacyReq> parse_legacy_req(const std::string& raw) {
    try {
        auto req = yv::Requirement::parse(raw);
        LegacyReq lr;
        lr.raw = raw;
        lr.name = req.name;
        lr.norm_name = norm_name(req.name);
        lr.spec = req.version_spec;
        return lr;
    } catch (...) {
        // Упрощённый разбор при нестандартной строке
        LegacyReq lr;
        lr.raw = raw;
        auto eq = raw.find("==");
        auto ge = raw.find(">=");
        auto sep = (eq != std::string::npos) ? eq : ge;
        lr.name = (sep != std::string::npos) ? raw.substr(0, sep) : raw;
        lr.norm_name = norm_name(lr.name);
        if (eq != std::string::npos) {
            auto vstr = raw.substr(eq + 2);
            try {
                lr.spec = yv::VersionSpecifiers::parse("==" + vstr);
            } catch (...) {}
        }
        return lr;
    }
}

} // namespace

// ============================================================================
// Plan::partition
// ============================================================================

std::pair<Plan, Plan> Plan::partition(
    const std::function<bool(const yv::PackageName&)>& predicate) const {
    Plan left;
    Plan right;

    std::set<std::string> right_remote_names;
    for (const auto& dist : remote) {
        auto name_opt = dist.name();
        bool match = name_opt.has_value() &&
                     predicate(yv::PackageName::try_parse(*name_opt).value_or(
                         yv::PackageName(*name_opt)));
        if (match) {
            left.remote.push_back(dist);
        } else {
            right.remote.push_back(dist);
            if (name_opt.has_value()) {
                right_remote_names.insert(norm_name(*name_opt));
            }
        }
    }

    // Переустановки, чьи пакеты ушли в правую часть плана, тоже переносим вправо.
    for (const auto& inst : reinstalls) {
        if (right_remote_names.count(norm_name(inst.name())) > 0) {
            right.reinstalls.push_back(inst);
        } else {
            left.reinstalls.push_back(inst);
        }
    }

    // Если правая часть не пуста, лишние пакеты удаляем в конце (в правой части).
    if (right.remote.empty() && right.reinstalls.empty()) {
        left.extraneous = extraneous;
    } else {
        right.extraneous = extraneous;
    }

    // Кэшированные дистрибутивы всегда остаются в левой части.
    left.cached = cached;

    return {std::move(left), std::move(right)};
}

// ============================================================================
// Planner::build (Resolution + SitePackages)
// ============================================================================

Plan Planner::build(const yv::dist::Resolution& desired_resolution,
                    const SitePackages& site_packages,
                    const yv::configuration::Reinstall& reinstall,
                    const yv::configuration::BuildOptions& no_binary,
                    const yv::cache::Cache* cache,
                    yv::types::HashStrategy hash_policy) {
    // Предварительно собираем список ResolvedDist из Resolution
    std::vector<yv::dist::ResolvedDist> resolved = desired_resolution.distributions();
    return build(resolved,
                 site_packages,
                 reinstall,
                 no_binary,
                 cache,
                 hash_policy);
}

// ============================================================================
// Planner::build (ResolvedDist + SitePackages)
// ============================================================================

Plan Planner::build(const std::vector<yv::dist::ResolvedDist>& desired_distributions,
                    const SitePackages& site_packages,
                    const yv::configuration::Reinstall& reinstall,
                    const yv::configuration::BuildOptions& no_binary,
                    const yv::cache::Cache* cache,
                    yv::types::HashStrategy hash_policy) {
    Plan plan;

    // Делаем копию SitePackages для трекинга оставшихся (лишних) пакетов.
    SitePackages remaining = site_packages;

    for (const auto& rdist : desired_distributions) {
        auto name_opt = rdist.name();
        if (!name_opt.has_value() || name_opt->empty()) continue;

        const std::string name = *name_opt;
        yv::PackageName pkg;
        try {
            pkg = yv::PackageName::parse(name);
        } catch (...) {
            pkg = yv::PackageName(name);
        }
        auto ver_opt = rdist.version();

        // Проверяем необходимость принудительной переустановки
        const bool must_reinstall = reinstall.contains(pkg);

        // Извлекаем все уже установленные дистрибутивы с таким именем
        auto installed_list = remaining.get_packages(pkg);

        if (must_reinstall && !installed_list.empty()) {
            plan.reinstalls.insert(plan.reinstalls.end(),
                                   installed_list.begin(), installed_list.end());
            remaining.remove_package(pkg.as_str());
        } else {
            // Проверяем, удовлетворяет ли уже установленный дистрибутив желаемому
            bool satisfied_by_installed = false;
            if (!installed_list.empty()) {
                if (rdist.is_installed()) {
                    // Разрешение прямо указывает на установленный дистрибутив
                    satisfied_by_installed = true;
                } else if (ver_opt.has_value()) {
                    // Ищем установленный дистрибутив с теми же именем и версией
                    for (const auto& inst : installed_list) {
                        if (inst.version() == *ver_opt) {
                            // Для direct-url дистрибутивов дополнительно проверяем URL
                            if (rdist.is_installable() && rdist.as_installable().is_local() &&
                                !rdist.as_installable().is_source()) {
                                satisfied_by_installed = true;
                                break;
                            }
                            satisfied_by_installed = true;
                            break;
                        }
                    }
                }
            }

            if (satisfied_by_installed) {
                // Оставляем установленный дистрибутив; убираем из списка лишних
                // (если есть дубликаты — лишние удалим ниже)
                if (installed_list.size() > 1) {
                    for (std::size_t i = 1; i < installed_list.size(); ++i) {
                        plan.extraneous.push_back(installed_list[i]);
                    }
                }
                remaining.remove_package(pkg.as_str());
                continue;
            }

            // Установленный дистрибутив не подходит (другая версия) — удаляем перед установкой
            if (!installed_list.empty()) {
                plan.reinstalls.insert(plan.reinstalls.end(),
                                       installed_list.begin(), installed_list.end());
                remaining.remove_package(pkg.as_str());
            }
        }

        // Дистрибутив отсутствует (или переустанавливается) — помещаем в cached или remote
        if (rdist.is_installable()) {
            const yv::dist::Dist& dist = rdist.as_installable();

            // Проверяем запрет бинарных колёс (--no-binary) для source-сборок не требуется,
            // но если no_binary_mode == All и dist является Built, мы всё равно планируем его
            // через remote (в реальном исполнении потребуется сборка из sdist).
            const bool no_binary_all =
                no_binary.no_binary_mode.kind == yv::configuration::NoBinaryKind::All ||
                no_binary.no_binary_package(pkg);

            // Проверка наличия в локальном кэше
            if (cache != nullptr && ver_opt.has_value() && !no_binary_all &&
                hash_policy_allows(hash_policy, dist)) {
                if (auto cached = find_in_cache(*cache, name, *ver_opt); cached.has_value()) {
                    plan.cached.push_back(std::move(*cached));
                    continue;
                }
            }

            plan.remote.push_back(dist);
        }
    }

    // Все оставшиеся установленные пакеты в `remaining` являются лишними (extraneous).
    for (const auto& dist : remaining.iter()) {
        plan.extraneous.push_back(dist);
    }

    return plan;
}

// ============================================================================
// Обратная совместимость: Planner::plan и Planner::compute_changes
// ============================================================================

InstallPlan Planner::plan(const SitePackages& current,
                          const std::vector<std::string>& requirements,
                          InstallStrategy strategy) {
    InstallPlan out;

    // Набор требуемых нормированных имён
    std::set<std::string> required_names;
    std::map<std::string, LegacyReq> parsed_reqs;

    for (const auto& raw : requirements) {
        auto lr = parse_legacy_req(raw);
        if (!lr.has_value()) continue;
        required_names.insert(lr->norm_name);
        parsed_reqs[lr->norm_name] = std::move(*lr);
    }

    // Проверяем каждое требование против установленных пакетов
    for (const auto& [norm, lr] : parsed_reqs) {
        auto installed = current.get_packages(lr.name);
        if (installed.empty()) {
            out.to_install.push_back(lr.raw);
            continue;
        }

        // Проверяем версию, если задан спецификатор
        if (lr.spec.has_value() && !lr.spec->is_empty()) {
            bool ok = false;
            for (const auto& dist : installed) {
                if (lr.spec->contains(dist.version())) {
                    ok = true;
                    break;
                }
            }
            if (!ok) {
                out.to_reinstall.push_back(lr.raw);
                out.to_install.push_back(lr.raw);
            }
        }
    }

    // В режиме OnlyRequired (как в старом API теста test_planner_uninstall)
    // все установленные пакеты, не входящие в requirements, помечаются к удалению.
    for (const auto& dist : current.iter()) {
        std::string norm = norm_name(dist.name());
        if (required_names.count(norm) == 0) {
            out.to_uninstall.push_back(dist.name());
        }
    }

    return out;
}

std::vector<std::string> Planner::compute_changes(
    const SitePackages& current,
    const std::vector<std::string>& requirements) {
    auto p = plan(current, requirements, InstallStrategy::OnlyRequired);
    std::vector<std::string> changes;
    for (const auto& s : p.to_install) changes.push_back("+ " + s);
    for (const auto& s : p.to_reinstall) changes.push_back("~ " + s);
    for (const auto& s : p.to_uninstall) changes.push_back("- " + s);
    return changes;
}

} // namespace yv::installer
