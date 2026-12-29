#include "yv/install_wheel/uninstall.hpp"

#include "yv/fs.hpp"
#include "yv/install_wheel/record.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <unordered_set>
#include <vector>

namespace yv::install {

// ============================================================================
// Проверка безопасности путей RECORD
// ============================================================================

bool is_safe_record_path(std::string_view rel) {
    if (rel.empty()) return false;
    // Обратные слэши также опасны при кросс-платформенной обработке
    for (char c : rel) {
        if (c == '\0') return false;
    }
    fs::path p{std::string(rel)};
    if (p.is_absolute()) return false;
    for (const auto& comp : p) {
        if (comp == "..") return false;
    }
    return true;
}

std::optional<fs::path> resolve_record_path(const fs::path& base_dir,
                                            std::string_view record_path) {
    if (record_path.empty()) return std::nullopt;
    for (char c : record_path) {
        if (c == '\0') return std::nullopt;
    }

    // Определяем допустимый корень окружения (install_root) согласно PEP 427:
    // - POSIX venv: `<env>/lib/pythonX.Y/site-packages` (или `dist-packages`) -> `<env>`
    // - Windows/PyPy venv: `<env>/Lib/site-packages` (или `lib/site-packages`) -> `<env>`
    // - Произвольный каталог site-packages: корень равен `base_dir` (запрет выхода через `..`).
    const fs::path norm_base = base_dir.lexically_normal();
    fs::path install_root = norm_base;
    {
        const std::string leaf = norm_base.filename().string();
        if (leaf == "site-packages" || leaf == "dist-packages") {
            const fs::path p1 = norm_base.parent_path();
            const std::string p1_name = p1.filename().string();
            const fs::path p2 = p1.parent_path();
            const std::string p2_name = p2.filename().string();
            if ((p2_name == "lib" || p2_name == "lib64") &&
                (p1_name.starts_with("python") || p1_name.starts_with("pypy"))) {
                install_root = p2.parent_path().lexically_normal();
            } else if ((p1_name == "Lib" || p1_name == "lib") && !p2.empty() && p2 != p2.root_path()) {
                install_root = p2.lexically_normal();
            }
        }
    }

    auto is_within = [](const fs::path& root, const fs::path& candidate) {
        if (root.empty()) return false;
        auto rit = root.begin();
        auto cit = candidate.begin();
        for (; rit != root.end(); ++rit, ++cit) {
            if (cit == candidate.end() || *rit != *cit) {
                return false;
            }
        }
        return true;
    };

    // Если путь в RECORD абсолютный — разрешаем только внутри install_root.
    if (record_path.front() == '/') {
        fs::path norm_abs = fs::path(std::string(record_path)).lexically_normal();
        if (is_within(install_root, norm_abs)) {
            return norm_abs;
        }
        // Повторно пробуем как относительный (ведущий `/` в некоторых старых wheel).
        std::string stripped(record_path);
        while (!stripped.empty() && stripped.front() == '/') stripped.erase(0, 1);
        if (stripped.empty()) return std::nullopt;
        fs::path rel_p(stripped);
        for (const auto& comp : rel_p) {
            if (comp == "..") return std::nullopt;
        }
        fs::path full = (norm_base / rel_p).lexically_normal();
        return is_within(norm_base, full) ? std::optional<fs::path>(full) : std::nullopt;
    }

    fs::path rel{std::string(record_path)};
    if (rel.is_absolute()) return std::nullopt;

    fs::path full = (norm_base / rel).lexically_normal();
    if (!is_within(install_root, full)) {
        return std::nullopt;
    }
    return full;
}

// ============================================================================
// Вспомогательные функции очистки
// ============================================================================

namespace {

/// Удалить пустые родительские директории вверх до `stop_dir` (не включая его).
void prune_empty_parents(const fs::path& start_dir,
                         const fs::path& stop_dir,
                         size_t& dirs_removed) {
    std::error_code ec;
    fs::path stop_norm = stop_dir.lexically_normal();
    fs::path cur = start_dir.lexically_normal();

    while (!cur.empty() && cur != stop_norm && cur != cur.root_path() && cur != "." && cur != "/") {
        // Убедиться, что cur находится внутри stop_norm (или равен ему)
        auto stop_it = stop_norm.begin();
        auto cur_it = cur.begin();
        bool inside = true;
        for (; stop_it != stop_norm.end(); ++stop_it, ++cur_it) {
            if (cur_it == cur.end() || *stop_it != *cur_it) {
                inside = false;
                break;
            }
        }
        if (!inside || cur == stop_norm) break;

        if (!fs::exists(cur, ec)) {
            cur = cur.parent_path();
            continue;
        }
        if (!fs::is_directory(cur, ec)) break;
        if (!fs::is_empty(cur, ec) || ec) break;

        if (fs::remove(cur, ec) && !ec) {
            ++dirs_removed;
        } else {
            break;
        }
        cur = cur.parent_path();
    }
}

/// Найти путь установки скрипта относительно base_dir и удалить возможные `.pyc`.
void remove_pyc_for_py(const fs::path& py_path, UninstallStats& stats) {
    std::error_code ec;
    fs::path pycache = py_path.parent_path() / "__pycache__";
    if (!fs::is_directory(pycache, ec)) return;

    std::string stem = py_path.stem().string();
    std::string prefix = stem + ".";
    for (const auto& entry : fs::directory_iterator(pycache, ec)) {
        std::string fname = entry.path().filename().string();
        if (fname.size() > 4 && fname.compare(fname.size() - 4, 4, ".pyc") == 0 &&
            fname.compare(0, prefix.size(), prefix) == 0) {
            if (fs::remove(entry.path(), ec)) {
                ++stats.file_count;
            }
        }
    }
    // Если __pycache__ опустел — удалить его
    if (fs::exists(pycache, ec) && fs::is_empty(pycache, ec)) {
        if (fs::remove(pycache, ec)) {
            ++stats.dir_count;
        }
    }
}

} // namespace

// ============================================================================
// uninstall_wheel
// ============================================================================

UninstallStats uninstall_wheel(const fs::path& dist_info_dir,
                               std::string_view os_name) {
    UninstallStats stats;
    std::error_code ec;
    if (!fs::exists(dist_info_dir, ec)) {
        return stats;
    }

    const fs::path site_packages = dist_info_dir.parent_path();
    const fs::path record_path = dist_info_dir / "RECORD";

    std::vector<RecordEntry> entries;
    if (fs::exists(record_path, ec)) {
        entries = read_record_file(record_path, true);
    }

    std::vector<fs::path> dirs_to_prune;
    std::unordered_set<std::string> seen_files;

    for (const auto& entry : entries) {
        // Пропустить сам RECORD
        if (entry.path == yv::fs_util::portable_display(dist_info_dir.filename() / "RECORD")) {
            continue;
        }
        auto resolved = resolve_record_path(site_packages, entry.path);
        if (!resolved.has_value()) {
            // Попытка выхода за пределы префикса/каталога установки — жёсткий отказ
            throw std::runtime_error("Refusing to uninstall file outside installation root: `" +
                                     entry.path + "`");
        }
        const fs::path& target = *resolved;
        std::string key = target.generic_string();
        if (!seen_files.insert(key).second) continue;

        // Проверка, что цель не является самим dist_info_dir или его родителем
        if (target == dist_info_dir) continue;

        std::error_code fec;
        if (fs::exists(fs::symlink_status(target, fec))) {
            if (target.extension() == ".py") {
                remove_pyc_for_py(target, stats);
            }
            if (fs::remove(target, fec) && !fec) {
                ++stats.file_count;
                dirs_to_prune.push_back(target.parent_path());
            } else if (fec) {
                throw std::runtime_error("Failed to remove installed file `" + target.string() +
                                         "`: " + fec.message());
            }
        }

        // На Windows удалить сопутствующие `.exe` / `.exe.manifest` для скриптов
        if (os_name == "nt" && target.extension() != ".exe") {
            for (const char* suff : {".exe", ".exe.manifest"}) {
                fs::path extra(target.string() + suff);
                std::error_code eec;
                if (fs::exists(extra, eec) && fs::remove(extra, eec) && !eec) {
                    ++stats.file_count;
                }
            }
        }
    }

    // Убедиться, что сам dist_info_dir не содержит ничего лишнего, кроме RECORD
    // (и записей, которые могли отсутствовать в RECORD); удаляем весь каталог целиком
    if (fs::exists(dist_info_dir, ec)) {
        // Для подсчёта файлов внутри dist-info, не попавших в RECORD
        fs::path rec_norm = record_path.lexically_normal();
        for (const auto& de : fs::recursive_directory_iterator(dist_info_dir, ec)) {
            if (de.is_regular_file(ec)) {
                std::string k = de.path().lexically_normal().generic_string();
                if (seen_files.insert(k).second) {
                    ++stats.file_count;
                }
            }
        }
        if (fs::remove_all(dist_info_dir, ec) && !ec) {
            ++stats.dir_count;
        } else if (ec) {
            throw std::runtime_error("Failed to remove dist-info directory `" +
                                     dist_info_dir.string() + "`: " + ec.message());
        }
    }

    // Подчищаем пустые родительские каталоги внутри site_packages
    std::sort(dirs_to_prune.begin(), dirs_to_prune.end(),
              [](const fs::path& a, const fs::path& b) {
                  return a.string().size() > b.string().size();
              });
    dirs_to_prune.erase(std::unique(dirs_to_prune.begin(), dirs_to_prune.end()),
                        dirs_to_prune.end());
    for (const auto& dir : dirs_to_prune) {
        prune_empty_parents(dir, site_packages, stats.dir_count);
    }

    return stats;
}

// ============================================================================
// uninstall_egg
// ============================================================================

UninstallStats uninstall_egg(const fs::path& egg_path) {
    UninstallStats stats;
    std::error_code ec;
    if (!fs::exists(egg_path, ec)) {
        throw std::runtime_error("Egg metadata does not exist: " + egg_path.string());
    }

    const fs::path parent = egg_path.parent_path();
    const std::string fname = egg_path.filename().string();
    const bool is_dir = fs::is_directory(egg_path, ec);
    const bool is_egg_info = fname.size() > 9 &&
                             fname.compare(fname.size() - 9, 9, ".egg-info") == 0;
    const bool is_egg = fname.size() > 4 &&
                        fname.compare(fname.size() - 4, 4, ".egg") == 0;
    if (!is_egg_info && !is_egg) {
        throw std::runtime_error("Not an egg distribution path: " + egg_path.string());
    }

    if (is_dir) {
        for (const auto& entry : fs::recursive_directory_iterator(egg_path, ec)) {
            if (entry.is_regular_file(ec)) {
                ++stats.file_count;
            } else if (entry.is_directory(ec)) {
                ++stats.dir_count;
            }
        }
        if (fs::remove_all(egg_path, ec) && !ec) {
            ++stats.dir_count;
        } else if (ec) {
            throw std::runtime_error("Failed to remove egg directory `" + egg_path.string() +
                                     "`: " + ec.message());
        }
    } else {
        if (fs::remove(egg_path, ec) && !ec) {
            ++stats.file_count;
        } else if (ec) {
            throw std::runtime_error("Failed to remove egg file `" + egg_path.string() +
                                     "`: " + ec.message());
        }
        // Для `.egg-info` также пробуем удалить `top_level.txt` / `PKG-INFO` рядом при наличии
    }

    if (!parent.empty()) {
        prune_empty_parents(parent, parent.parent_path(), stats.dir_count);
    }
    return stats;
}

// ============================================================================
// uninstall_legacy_editable
// ============================================================================

UninstallStats uninstall_legacy_editable(const fs::path& pth_file,
                                         std::optional<fs::path> editable_dir) {
    UninstallStats stats;
    std::error_code ec;
    if (fs::exists(pth_file, ec)) {
        if (fs::remove(pth_file, ec) && !ec) {
            ++stats.file_count;
        } else if (ec) {
            throw std::runtime_error("Failed to remove legacy editable `.pth` file `" +
                                     pth_file.string() + "`: " + ec.message());
        }
    } else if (!editable_dir.has_value()) {
        throw std::runtime_error("Legacy editable `.pth` file does not exist: " + pth_file.string());
    }

    if (editable_dir.has_value() && fs::exists(*editable_dir, ec)) {
        for (const auto& entry : fs::recursive_directory_iterator(*editable_dir, ec)) {
            if (entry.is_regular_file(ec)) ++stats.file_count;
            else if (entry.is_directory(ec)) ++stats.dir_count;
        }
        if (fs::remove_all(*editable_dir, ec) && !ec) {
            ++stats.dir_count;
        } else if (ec) {
            throw std::runtime_error("Failed to remove legacy editable directory `" +
                                     editable_dir->string() + "`: " + ec.message());
        }
    }
    return stats;
}

} // namespace yv::install
