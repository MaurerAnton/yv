#include "yv/cache.hpp"
#include "yv/fs.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <vector>

#ifdef __unix__
#include <sys/stat.h>
#endif

namespace yv::cache {

namespace {

uint64_t estimate_coarse_file_size(const fs::path& path, const fs::file_status& st) {
    std::error_code ec;
#ifdef __unix__
    struct stat sb{};
    if (::lstat(path.c_str(), &sb) == 0) {
        if (S_ISREG(sb.st_mode)) {
            if (sb.st_nlink == 1) {
                return static_cast<uint64_t>(sb.st_blocks) * 512ULL;
            }
            return 0;
        }
        if (S_ISLNK(sb.st_mode)) {
            return static_cast<uint64_t>(std::max<off_t>(0, sb.st_size));
        }
    }
#endif
    auto sz = fs::file_size(path, ec);
    if (ec) return 0;
    (void)st;
    return static_cast<uint64_t>(sz);
}

void accumulate_file_stats(const fs::path& path,
                           const fs::file_status& st,
                           RemovalAccounting accounting,
                           Removal& out) {
    uint64_t bytes = estimate_coarse_file_size(path, st);
    out.total_bytes += bytes;
    out.coarse_bytes += bytes;

    if (accounting == RemovalAccounting::Fine) {
        if (out.physical_bytes.kind == PhysicalBytesKind::Unavailable) {
            out.physical_bytes = PhysicalBytes::measured(0);
        }
        if (out.physical_bytes.kind == PhysicalBytesKind::Measured ||
            out.physical_bytes.kind == PhysicalBytesKind::LowerBound) {
            std::error_code ec;
            try {
                uint64_t phys = yv::fs_util::physical_space(path, &ec);
                if (ec) {
                    out.physical_bytes.kind = PhysicalBytesKind::LowerBound;
                } else {
                    out.physical_bytes.bytes += phys;
                }
            } catch (const yv::fs_util::PhysicalSpaceError& ex) {
                if (ex.unsupported) {
                    out.physical_bytes = PhysicalBytes::unavailable();
                } else {
                    out.physical_bytes.kind = PhysicalBytesKind::LowerBound;
                }
            }
        }
    }
}

void remove_single_entry(const fs::path& path, std::error_code& ec) {
    auto st = fs::symlink_status(path, ec);
    if (ec) {
        if (ec == std::errc::no_such_file_or_directory) {
            ec.clear();
        }
        return;
    }
    // Никогда не следуем по симлинкам: удаляем саму ссылку
    if (fs::is_symlink(st)) {
        fs::remove(path, ec);
        return;
    }
    if (fs::is_directory(st)) {
        fs::remove_all(path, ec);
        return;
    }
    fs::remove(path, ec);
    if (ec) {
        // Попытка снять read-only на Unix/файле
#ifdef __unix__
        struct stat sb{};
        if (::lstat(path.c_str(), &sb) == 0 && !S_ISLNK(sb.st_mode)) {
            ::chmod(path.c_str(), sb.st_mode | S_IRUSR | S_IWUSR);
            ec.clear();
            fs::remove(path, ec);
        }
#endif
    }
}

Removal rm_rf_recursive(const fs::path& path,
                        RemovalAccounting accounting,
                        bool preserve_cache_root,
                        CleanReporter* reporter) {
    Removal summary;
    std::error_code ec;
    auto st = fs::symlink_status(path, ec);
    if (ec) {
        if (ec == std::errc::no_such_file_or_directory) {
            return summary;
        }
        return summary;
    }

    // Не-каталог (включая симлинки и файлы)
    if (!fs::is_directory(st)) {
        summary.num_files += 1;
        accumulate_file_stats(path, st, accounting, summary);
        remove_single_entry(path, ec);
        if (reporter) reporter->on_clean();
        return summary;
    }

    // Каталог: собираем записи без следования по симлинкам и удаляем снизу вверх
    std::vector<fs::path> files_to_remove;
    std::vector<std::pair<fs::path, fs::file_status>> file_stats;
    std::vector<fs::path> dirs_to_remove;

    std::vector<fs::path> stack;
    stack.push_back(path);
    while (!stack.empty()) {
        fs::path cur = std::move(stack.back());
        stack.pop_back();

        fs::directory_iterator it(cur, ec);
        if (ec) {
            // Попытаться сделать каталог читаемым
#ifdef __unix__
            ::chmod(cur.c_str(), S_IRUSR | S_IWUSR | S_IXUSR);
            ec.clear();
            it = fs::directory_iterator(cur, ec);
#endif
            if (ec) continue;
        }

        bool is_root = (cur == path);
        if (!is_root || !preserve_cache_root) {
            if (!is_root) {
                dirs_to_remove.push_back(cur);
            }
        }

        for (const auto& entry : it) {
            const fs::path& ep = entry.path();
            std::string fname = ep.filename().string();

            // При preserve_cache_root сохраняем .lock и валидный CACHEDIR.TAG на верхнем уровне
            if (preserve_cache_root && is_root) {
                if (fname == ".lock") continue;
                if (fname == "CACHEDIR.TAG" && yv::fs_util::has_cachedir_tag(path)) continue;
            }

            std::error_code sec;
            auto est = fs::symlink_status(ep, sec);
            if (sec) continue;

            if (fs::is_directory(est)) {
                stack.push_back(ep);
            } else {
                files_to_remove.push_back(ep);
                file_stats.emplace_back(ep, est);
            }
        }
    }

    for (std::size_t i = 0; i < files_to_remove.size(); ++i) {
        summary.num_files += 1;
        accumulate_file_stats(files_to_remove[i], file_stats[i].second, accounting, summary);
        std::error_code rec;
        remove_single_entry(files_to_remove[i], rec);
        if (reporter) reporter->on_clean();
    }

    if (!preserve_cache_root) {
        // Удаляем сам корневой каталог
        dirs_to_remove.push_back(path);
    }

    // dirs_to_remove упорядочены от детей к родителю (LIFO обхода стека), но для надёжности
    // сортируем по убыванию длины пути
    std::sort(dirs_to_remove.begin(), dirs_to_remove.end(),
              [](const fs::path& a, const fs::path& b) {
                  return a.generic_string().size() > b.generic_string().size();
              });

    for (const auto& dir : dirs_to_remove) {
        std::error_code rec;
        fs::remove(dir, rec);
        if (!rec) {
            summary.num_dirs += 1;
            if (reporter) reporter->on_clean();
        } else {
            // Повторная попытка после снятия ограничений прав
#ifdef __unix__
            ::chmod(dir.c_str(), S_IRUSR | S_IWUSR | S_IXUSR);
            rec.clear();
            fs::remove(dir, rec);
            if (!rec) {
                summary.num_dirs += 1;
                if (reporter) reporter->on_clean();
            }
#endif
        }
    }

    if (reporter) reporter->on_complete();
    return summary;
}

} // namespace

PhysicalBytes PhysicalBytes::combine(const PhysicalBytes& other) const {
    if (kind == PhysicalBytesKind::Unavailable || other.kind == PhysicalBytesKind::Unavailable) {
        return PhysicalBytes::unavailable();
    }
    if (kind == PhysicalBytesKind::Measured && other.kind == PhysicalBytesKind::Measured) {
        return PhysicalBytes::measured(bytes + other.bytes);
    }
    return PhysicalBytes::lower_bound(bytes + other.bytes);
}

Removal rm_rf(const fs::path& path) {
    return rm_rf_recursive(path, RemovalAccounting::Coarse, false, nullptr);
}

Removal Cache::rm_rf_with_report(const fs::path& path,
                                 bool preserve_cache_root,
                                 CleanReporter* reporter) const {
    return rm_rf_recursive(path, _removal_accounting, preserve_cache_root, reporter);
}

Removal Cache::remove_path(const fs::path& path) {
    return rm_rf_recursive(path, _removal_accounting, false, nullptr);
}

Removal Cache::size() const {
    // Оценить размер всего кэша без удаления: обходим корень
    Removal total;
    std::error_code ec;
    if (!fs::exists(_root, ec)) return total;

    for (auto it = fs::recursive_directory_iterator(
             _root, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        if (ec) break;
        auto st = it->symlink_status(ec);
        if (ec) continue;
        if (fs::is_directory(st)) {
            total.num_dirs += 1;
        } else {
            total.num_files += 1;
            uint64_t bytes = estimate_coarse_file_size(it->path(), st);
            total.total_bytes += bytes;
            total.coarse_bytes += bytes;
        }
    }
    return total;
}

} // namespace yv::cache
