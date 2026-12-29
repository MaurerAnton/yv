// Операции над Lock: поиск пакетов и преобразование в Resolution.

#include "yv/lock/operations.hpp"

#include <algorithm>
#include <deque>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace yv::lock {

namespace {

std::string norm_name(std::string_view n) {
    return yv::PackageName(std::string(n)).as_str();
}

std::string strip_sha256_prefix(std::string_view hash) {
    const std::string_view prefix = "sha256:";
    if (hash.starts_with(prefix)) return std::string(hash.substr(prefix.size()));
    return std::string(hash);
}

// Проверка маркера по окружению с использованием yv::MarkerTree (с fallback).
bool evaluate_marker_safe(const std::optional<std::string>& marker_str,
                          const yv::MarkerEnvironment& env,
                          const std::vector<std::string>& extras,
                          const std::vector<std::string>& groups) {
    if (!marker_str.has_value() || marker_str->empty()) return true;
    try {
        auto tree = yv::MarkerTree::parse(*marker_str);
        return tree.evaluate(env, extras, groups);
    } catch (...) {
        // Простой эвристический fallback для некорректных маркеров
        const std::string& m = *marker_str;
        if (m.find("sys_platform == 'win32'") != std::string::npos ||
            m.find("sys_platform == \"win32\"") != std::string::npos) {
            if (env.sys_platform != "win32") return false;
        }
        if (m.find("sys_platform == 'linux'") != std::string::npos ||
            m.find("sys_platform == \"linux\"") != std::string::npos) {
            if (env.sys_platform != "linux") return false;
        }
        if (m.find("sys_platform == 'darwin'") != std::string::npos ||
            m.find("sys_platform == \"darwin\"") != std::string::npos) {
            if (env.sys_platform != "darwin") return false;
        }
        return true;
    }
}

bool package_matches_env(const Package& pkg,
                         const yv::MarkerEnvironment& env,
                         const std::vector<std::string>& extras,
                         const std::vector<std::string>& groups) {
    if (pkg.resolution_markers.empty()) return true;
    for (const auto& rm : pkg.resolution_markers) {
        if (evaluate_marker_safe(rm, env, extras, groups)) return true;
    }
    return false;
}

yv::dist::PackageId make_package_id(const Package& pkg) {
    return yv::dist::PackageId(pkg.name, pkg.version);
}

yv::dist::File make_file(const std::string& filename,
                         const std::string& url,
                         const std::string& hash,
                         std::optional<std::uint64_t> size,
                         const std::optional<std::string>& upload_time) {
    (void)upload_time;
    yv::pypi::Hashes hashes;
    std::string sha256 = strip_sha256_prefix(hash);
    if (!sha256.empty()) {
        hashes.sha256 = yv::SmallString(sha256);
    }
    yv::dist::FileLocation loc =
        (!url.empty() && url.find("://") != std::string::npos)
            ? yv::dist::FileLocation::absolute(url)
            : yv::dist::FileLocation::relative(url.empty() ? filename : url);
    return yv::dist::File(filename, std::move(loc), std::move(hashes), std::nullopt, size);
}

std::optional<yv::dist::Dist> build_direct_url_wheel(const Wheel& w) {
    using namespace yv::dist;
    DirectUrlBuiltDist dubd;
    dubd.filename = w.filename();
    dubd.url = w.url;
    dubd.location = w.url;
    dubd.parsed_filename = w.parsed_filename();
    BuiltDist bd;
    bd.inner() = std::move(dubd);
    return Dist(std::move(bd));
}

std::string resolve_local_install_path(const std::string& raw,
                                       const std::filesystem::path& install_root) {
    if (install_root.empty() || raw.empty()) return raw;
    std::filesystem::path p(raw);
    if (p.is_relative()) {
        return (install_root / p).lexically_normal().string();
    }
    return raw;
}

std::optional<yv::dist::Dist> build_dist_for_package(const Package& pkg,
                                                     const std::filesystem::path& install_root) {
    using namespace yv::dist;
    if (pkg.source.kind == Source::Kind::Registry) {
        IndexUrl idx = IndexUrl::parse(
            pkg.source.value.empty() ? "https://pypi.org/simple" : pkg.source.value);
        if (!pkg.wheels.empty()) {
            RegistryBuiltDist rbd;
            for (const auto& w : pkg.wheels) {
                RegistryBuiltWheel rw;
                rw.filename = w.filename();
                rw.file = std::make_shared<File>(
                    make_file(rw.filename, w.url, w.hash, w.size, w.upload_time));
                rw.index = idx;
                rw.parsed_filename = w.parsed_filename();
                if (auto v = yv::Version::try_parse(pkg.version)) rw.version = *v;
                rbd.wheels.push_back(std::move(rw));
            }
            rbd.best_wheel_index = 0;
            return Dist(BuiltDist::registry(std::move(rbd.wheels)));
        }
        if (pkg.sdist.has_value()) {
            RegistrySourceDist rsd;
            rsd.name = pkg.name;
            rsd.version = pkg.version;
            std::string fname = pkg.sdist->filename();
            rsd.file = std::make_shared<File>(make_file(
                fname, pkg.sdist->url, pkg.sdist->hash, pkg.sdist->size, pkg.sdist->upload_time));
            rsd.ext = parse_source_dist_extension(fname).value_or(SourceDistExtension::TarGz);
            rsd.index = idx;
            SourceDist sd;
            sd.inner() = std::move(rsd);
            return Dist(std::move(sd));
        }
        return Dist(BuiltDist::registry(std::vector<RegistryBuiltWheel>{}));
    }

    if (pkg.source.kind == Source::Kind::Virtual ||
        pkg.source.kind == Source::Kind::Editable ||
        pkg.source.kind == Source::Kind::Directory) {
        DirectorySourceDist dsd;
        dsd.name = pkg.name;
        dsd.install_path = resolve_local_install_path(pkg.source.value, install_root);
        dsd.editable = (pkg.source.kind == Source::Kind::Editable);
        dsd.is_virtual = (pkg.source.kind == Source::Kind::Virtual);
        dsd.url = "file://" + dsd.install_path;
        dsd.subdirectory = pkg.source.subdirectory;
        if (auto v = yv::Version::try_parse(pkg.version)) dsd.version = *v;
        SourceDist sd;
        sd.inner() = std::move(dsd);
        return Dist(std::move(sd));
    }

    if (pkg.source.kind == Source::Kind::Git) {
        GitDirectorySourceDist gdsd;
        gdsd.name = pkg.name;
        gdsd.git_url = pkg.source.value;
        gdsd.subdirectory = pkg.source.subdirectory;
        gdsd.url = pkg.source.value;
        gdsd.editable = false;
        if (auto parsed = yv::git::GitUrl::parse(pkg.source.value);
            std::holds_alternative<yv::git::GitUrl>(parsed)) {
            gdsd.parsed_git_url = std::get<yv::git::GitUrl>(std::move(parsed));
        }
        if (auto v = yv::Version::try_parse(pkg.version)) gdsd.version = *v;
        SourceDist sd;
        sd.inner() = std::move(gdsd);
        return Dist(std::move(sd));
    }

    if (pkg.source.kind == Source::Kind::Path) {
        if (!pkg.wheels.empty()) return build_direct_url_wheel(pkg.wheels.front());
        PathSourceDist psd;
        psd.name = pkg.name;
        psd.version = pkg.version;
        psd.install_path = resolve_local_install_path(pkg.source.value, install_root);
        psd.url = "file://" + psd.install_path;
        if (pkg.sdist.has_value()) {
            std::string fname = pkg.sdist->filename();
            psd.ext = parse_source_dist_extension(fname).value_or(SourceDistExtension::TarGz);
        }
        SourceDist sd;
        sd.inner() = std::move(psd);
        return Dist(std::move(sd));
    }

    if (pkg.source.kind == Source::Kind::Url) {
        if (!pkg.wheels.empty()) return build_direct_url_wheel(pkg.wheels.front());
        DirectUrlSourceDist dsd;
        dsd.name = pkg.name;
        dsd.location = pkg.source.value;
        dsd.url = pkg.source.value;
        dsd.subdirectory = pkg.source.subdirectory;
        if (pkg.sdist.has_value()) {
            std::string fname = pkg.sdist->filename();
            dsd.ext = parse_source_dist_extension(fname).value_or(SourceDistExtension::TarGz);
        }
        if (auto v = yv::Version::try_parse(pkg.version)) dsd.version = *v;
        SourceDist sd;
        sd.inner() = std::move(dsd);
        return Dist(std::move(sd));
    }
    return std::nullopt;
}

} // namespace

// Lock: поиск пакетов

const Package* Lock::find_package(std::string_view name,
                                  std::optional<std::string_view> version) const {
    const std::string target = norm_name(name);
    for (const auto& pkg : packages) {
        if (norm_name(pkg.name) != target) continue;
        if (version.has_value() && pkg.version != *version) continue;
        return &pkg;
    }
    return nullptr;
}

std::vector<const Package*> Lock::packages_by_name(std::string_view name) const {
    const std::string target = norm_name(name);
    std::vector<const Package*> result;
    for (const auto& pkg : packages) {
        if (norm_name(pkg.name) == target) {
            result.push_back(&pkg);
        }
    }
    return result;
}

// Lock: преобразование в Resolution для конкретного окружения

yv::dist::Resolution Lock::to_resolution(const yv::MarkerEnvironment& env,
                                         const std::vector<std::string>& extras,
                                         const std::vector<std::string>& groups,
                                         const std::vector<std::string>& root_packages,
                                         const std::filesystem::path& install_root) const {
    yv::dist::Resolution resolution;

    // Индекс всех пакетов по нормализованному имени
    std::unordered_map<std::string, std::vector<std::size_t>> by_name;
    for (std::size_t i = 0; i < packages.size(); ++i) {
        by_name[norm_name(packages[i].name)].push_back(i);
    }

    // Очередь обхода: (индекс пакета, активные extras для этого пакета, активные группы)
    struct WorkItem {
        std::size_t pkg_idx;
        std::set<std::string> active_extras;
        std::set<std::string> active_groups;
    };

    std::deque<WorkItem> queue;
    std::unordered_set<std::size_t> visited_pkgs;
    // Отслеживание уже обработанных (pkg_idx, extra) и (pkg_idx, group)
    std::set<std::pair<std::size_t, std::string>> expanded_extras;
    std::set<std::pair<std::size_t, std::string>> expanded_groups;

    // Выбор корневых пакетов: если root_packages не заданы, берём все локальные/virtual/editable пакеты.
    if (!root_packages.empty()) {
        for (const auto& rp : root_packages) {
            const std::string rn = norm_name(rp);
            auto it = by_name.find(rn);
            if (it == by_name.end()) continue;
            for (std::size_t idx : it->second) {
                if (!package_matches_env(packages[idx], env, extras, groups)) continue;
                WorkItem wi{idx, {}, {}};
                for (const auto& e : extras) wi.active_extras.insert(norm_name(e));
                for (const auto& g : groups) wi.active_groups.insert(norm_name(g));
                queue.push_back(std::move(wi));
            }
        }
    } else {
        for (std::size_t i = 0; i < packages.size(); ++i) {
            const auto& pkg = packages[i];
            if (pkg.source.is_local() && package_matches_env(pkg, env, extras, groups)) {
                WorkItem wi{i, {}, {}};
                for (const auto& e : extras) wi.active_extras.insert(norm_name(e));
                for (const auto& g : groups) wi.active_groups.insert(norm_name(g));
                queue.push_back(std::move(wi));
            }
        }
        // Если локальных корневых пакетов нет (например, lock-файл PEP 723 скрипта),
        // включаем все пакеты, удовлетворяющие маркерам окружения.
        if (queue.empty()) {
            for (std::size_t i = 0; i < packages.size(); ++i) {
                if (package_matches_env(packages[i], env, extras, groups)) {
                    WorkItem wi{i, {}, {}};
                    for (const auto& e : extras) wi.active_extras.insert(norm_name(e));
                    for (const auto& g : groups) wi.active_groups.insert(norm_name(g));
                    queue.push_back(std::move(wi));
                }
            }
        }
    }

    auto enqueue_dep = [&](const Dependency& dep, std::size_t parent_idx) {
        if (!evaluate_marker_safe(dep.marker, env, extras, groups)) return;
        const std::string dn = norm_name(dep.name);

        // Выбираем подходящий пакет из lock-файла
        const Package* target = nullptr;
        if (auto it = by_name.find(dn); it != by_name.end()) {
            for (std::size_t idx : it->second) {
                const auto& cand = packages[idx];
                if (!package_matches_env(cand, env, extras, groups)) continue;
                if (dep.version.has_value() && cand.version != *dep.version) continue;
                if (dep.source.has_value() && !(cand.source == *dep.source)) continue;
                target = &cand;
                break;
            }
            if (!target) {
                // Fallback без проверки source/version
                for (std::size_t idx : it->second) {
                    if (!package_matches_env(packages[idx], env, extras, groups)) continue;
                    target = &packages[idx];
                    break;
                }
            }
        }
        if (!target) return;
        std::size_t tidx = static_cast<std::size_t>(target - packages.data());
        (void)parent_idx;

        WorkItem wi{tidx, {}, {}};
        for (const auto& e : dep.extra) wi.active_extras.insert(norm_name(e));
        for (const auto& e : extras) wi.active_extras.insert(norm_name(e));
        for (const auto& g : groups) wi.active_groups.insert(norm_name(g));
        queue.push_back(std::move(wi));
    };

    while (!queue.empty()) {
        WorkItem item = std::move(queue.front());
        queue.pop_front();
        const Package& pkg = packages[item.pkg_idx];

        // Добавляем пакет в Resolution один раз
        if (visited_pkgs.insert(item.pkg_idx).second) {
            auto dist_opt = build_dist_for_package(pkg, install_root);
            yv::dist::PackageId pid = make_package_id(pkg);
            if (dist_opt.has_value()) {
                resolution.add_distribution(pid, std::move(*dist_opt));
            } else {
                resolution.add_distribution(pid, yv::dist::Dist{});
            }
            // Регистрируем корневое требование (для корневых локальных пакетов)
            yv::Requirement req;
            req.name = norm_name(pkg.name);
            req.version_spec = yv::VersionSpecifiers::parse("==" + pkg.version);
            resolution.add_requirement(yv::dist::Requirement(std::move(req)));
        }

        // Базовые зависимости
        for (const auto& dep : pkg.dependencies) {
            enqueue_dep(dep, item.pkg_idx);
        }

        // Optional dependencies: обрабатываем только запрошенные extras
        for (const auto& [raw_extra, deps] : pkg.optional_dependencies) {
            const std::string ex = norm_name(raw_extra);
            bool active = item.active_extras.contains(ex);
            // Также проверяем глобально переданные extras
            if (!active) {
                for (const auto& ge : extras) {
                    if (norm_name(ge) == ex) { active = true; break; }
                }
            }
            if (active && expanded_extras.insert({item.pkg_idx, ex}).second) {
                for (const auto& dep : deps) {
                    enqueue_dep(dep, item.pkg_idx);
                }
            }
        }

        // Dev dependencies: обрабатываем только запрошенные групп
        for (const auto& [raw_group, deps] : pkg.dev_dependencies) {
            const std::string gr = norm_name(raw_group);
            bool active = item.active_groups.contains(gr);
            if (!active) {
                for (const auto& gg : groups) {
                    if (norm_name(gg) == gr) { active = true; break; }
                }
            }
            if (active && expanded_groups.insert({item.pkg_idx, gr}).second) {
                for (const auto& dep : deps) {
                    enqueue_dep(dep, item.pkg_idx);
                }
            }
        }
    }

    return resolution;
}

} // namespace yv::lock
