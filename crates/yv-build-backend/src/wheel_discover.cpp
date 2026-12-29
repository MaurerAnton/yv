// yv-build-backend: обнаружение модулей и файлов для wheel (src/, плоский, namespace, data, built-data)

#include "yv/build_backend/wheel.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <vector>

namespace yv::build_backend {

namespace {

bool is_python_source_file(const std::filesystem::path& rel) {
    auto ext = rel.extension().string();
    return ext == ".py" || ext == ".pyi" || rel.filename() == "__init__.py" || rel.filename() == "__init__.pyi";
}

bool has_python_files(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec) return false;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) break;
        if (e.is_regular_file() && is_python_source_file(e.path())) return true;
    }
    return false;
}

bool is_executable_file(const std::filesystem::path& p) {
    std::error_code ec;
    auto st = std::filesystem::status(p, ec);
    if (ec) return false;
    auto perms = st.permissions();
    return (perms & (std::filesystem::perms::owner_exec |
                     std::filesystem::perms::group_exec |
                     std::filesystem::perms::others_exec)) != std::filesystem::perms::none;
}

void collect_tree(const std::filesystem::path& source_tree,
                  const std::filesystem::path& current_dir,
                  const std::string& wheel_prefix,
                  const BuildBackendSettings& settings,
                  const std::function<bool(const std::filesystem::path&, bool)>& extra_filter,
                  std::vector<WheelFileEntry>& out) {
    std::error_code ec;
    if (!std::filesystem::is_directory(current_dir, ec) || ec) return;

    std::vector<std::filesystem::directory_entry> entries;
    for (const auto& entry : std::filesystem::directory_iterator(current_dir, ec)) {
        if (ec) break;
        entries.push_back(entry);
    }
    std::sort(entries.begin(), entries.end(),
              [](const auto& a, const auto& b) { return a.path().filename() < b.path().filename(); });

    for (const auto& entry : entries) {
        auto path = entry.path();
        auto rel_to_source = std::filesystem::relative(path, source_tree, ec);
        if (ec) continue;

        bool is_dir = entry.is_directory(ec);
        if (is_dir) {
            if (settings.is_default_excluded(rel_to_source, true)) continue;
            if (extra_filter && !extra_filter(rel_to_source, true)) continue;
            auto sub_name = path.filename().string();
            std::string next_prefix = wheel_prefix.empty() ? sub_name : (wheel_prefix + "/" + sub_name);
            collect_tree(source_tree, path, next_prefix, settings, extra_filter, out);
        } else if (entry.is_regular_file(ec)) {
            if (settings.is_default_excluded(rel_to_source, false)) continue;
            if (extra_filter && !extra_filter(rel_to_source, false)) continue;
            auto file_name = path.filename().string();
            std::string wheel_path = wheel_prefix.empty() ? file_name : (wheel_prefix + "/" + file_name);
            std::error_code sz_ec;
            auto sz = std::filesystem::file_size(path, sz_ec);
            out.push_back(WheelFileEntry{
                std::move(wheel_path),
                path,
                is_executable_file(path),
                sz_ec ? 0ULL : static_cast<std::uint64_t>(sz),
            });
        }
    }
}

} // namespace

// ============================================================================
// detect_module_name
// ============================================================================

std::string detect_module_name(const std::filesystem::path& source_tree,
                               const BuildBackendSettings& settings) {
    if (settings.module_name && !settings.module_name->empty()) {
        return *settings.module_name;
    }

    auto module_root = settings.resolve_module_root(source_tree);
    std::vector<std::string> candidates;
    std::error_code ec;

    if (std::filesystem::is_directory(module_root, ec) && !ec) {
        for (const auto& entry : std::filesystem::directory_iterator(module_root, ec)) {
            if (ec) break;
            if (!entry.is_directory(ec)) continue;
            auto name = entry.path().filename().string();
            if (name.empty() || name[0] == '.' || name == "tests" || name == "test" ||
                name == "__pycache__" || name == "build" || name == "dist") {
                continue;
            }
            if (std::filesystem::is_regular_file(entry.path() / "__init__.py", ec) && !ec) {
                candidates.push_back(name);
            }
        }
    }

    if (candidates.empty()) {
        if (std::filesystem::is_directory(module_root, ec) && !ec) {
            for (const auto& entry : std::filesystem::directory_iterator(module_root, ec)) {
                if (ec) break;
                auto name = entry.path().filename().string();
                if (name.empty() || name[0] == '.' || name == "tests" || name == "test" ||
                    name == "__pycache__" || name == "build" || name == "dist") {
                    continue;
                }
                if (entry.is_directory(ec) && has_python_files(entry.path())) {
                    candidates.push_back(name);
                } else if (entry.is_regular_file(ec) && entry.path().extension() == ".py") {
                    candidates.push_back(entry.path().stem().string());
                }
            }
        }
    }

    if (!candidates.empty()) {
        std::sort(candidates.begin(), candidates.end());
        return candidates.front();
    }

    try {
        auto meta = PyProjectMetadata::from_source_tree(source_tree);
        return meta.name.as_str();
    } catch (...) {
        return "package";
    }
}

// ============================================================================
// list_wheel_files
// ============================================================================

std::vector<WheelFileEntry> list_wheel_files(const std::filesystem::path& source_tree,
                                             const BuildBackendSettings& settings) {
    auto meta = PyProjectMetadata::from_source_tree(source_tree);
    return list_wheel_files(source_tree, settings, meta);
}

std::vector<WheelFileEntry> list_wheel_files(const std::filesystem::path& source_tree,
                                             const BuildBackendSettings& settings,
                                             const PyProjectMetadata& metadata) {
    auto module_root = settings.resolve_module_root(source_tree);
    std::string mod_name = detect_module_name(source_tree, settings);
    std::vector<WheelFileEntry> files;

    auto mod_dir = module_root / mod_name;
    auto mod_file = module_root / (mod_name + ".py");
    std::error_code ec;

    auto wheel_filter = [&](const std::filesystem::path& rel_to_source, bool is_dir) {
        return settings.should_include_in_wheel(rel_to_source, is_dir);
    };

    if (!settings.source_include.empty()) {
        if (std::filesystem::is_directory(module_root, ec) && !ec) {
            std::vector<std::filesystem::directory_entry> ents;
            for (const auto& e : std::filesystem::directory_iterator(module_root, ec)) {
                if (ec) break;
                ents.push_back(e);
            }
            std::sort(ents.begin(), ents.end(), [](const auto& a, const auto& b) {
                return a.path().filename() < b.path().filename();
            });
            for (const auto& e : ents) {
                auto n = e.path().filename().string();
                if (settings.is_default_excluded(n, e.is_directory(ec))) continue;
                collect_tree(source_tree, e.path(), n, settings, wheel_filter, files);
            }
        }
    } else if (std::filesystem::is_directory(mod_dir, ec) && !ec) {
        // Обычный пакет или namespace-пакет (PEP 420)
        collect_tree(source_tree, mod_dir, mod_name, settings, wheel_filter, files);
    } else if (std::filesystem::is_regular_file(mod_file, ec) && !ec) {
        auto rel = std::filesystem::relative(mod_file, source_tree, ec);
        if (!ec && settings.should_include_in_wheel(rel, false)) {
            std::error_code sz_ec;
            auto sz = std::filesystem::file_size(mod_file, sz_ec);
            files.push_back(WheelFileEntry{
                mod_name + ".py",
                mod_file,
                is_executable_file(mod_file),
                sz_ec ? 0ULL : static_cast<std::uint64_t>(sz),
            });
        }
    } else if (std::filesystem::is_directory(module_root, ec) && !ec) {
        // Fallback: одиночные python-модули в module_root
        for (const auto& e : std::filesystem::directory_iterator(module_root, ec)) {
            if (ec) break;
            auto n = e.path().filename().string();
            if (n.empty() || n[0] == '.' || n == "tests" || n == "test" ||
                n == "__pycache__" || n == "build" || n == "dist") {
                continue;
            }
            if (e.is_directory(ec) && has_python_files(e.path())) {
                collect_tree(source_tree, e.path(), n, settings, wheel_filter, files);
            } else if (e.is_regular_file(ec) && e.path().extension() == ".py") {
                auto rel = std::filesystem::relative(e.path(), source_tree, ec);
                if (!ec && settings.should_include_in_wheel(rel, false)) {
                    std::error_code sz_ec;
                    auto sz = std::filesystem::file_size(e.path(), sz_ec);
                    files.push_back(WheelFileEntry{
                        n,
                        e.path(),
                        is_executable_file(e.path()),
                        sz_ec ? 0ULL : static_cast<std::uint64_t>(sz),
                    });
                }
            }
        }
    }

    // Каталоги data scheme (purelib/platlib/headers/scripts/data)
    std::string data_root_name = metadata.name.as_dist_info_name() + "-" +
                                 metadata.version.to_string() + ".data";
    for (const auto& [scheme, dir_rel] : settings.data_dirs) {
        auto disk_dir = source_tree / dir_rel;
        if (!std::filesystem::is_directory(disk_dir, ec) || ec) continue;
        std::string target_prefix = data_root_name + "/" + std::string(data_scheme_name(scheme));
        collect_tree(source_tree, disk_dir, target_prefix, settings, wheel_filter, files);
    }

    // built-data (предсобранные файлы в корень wheel)
    if (settings.built_data && !settings.built_data->empty()) {
        auto bd_dir = source_tree / *settings.built_data;
        if (std::filesystem::is_directory(bd_dir, ec) && !ec) {
            collect_tree(source_tree, bd_dir, "", settings, wheel_filter, files);
        }
    }

    std::sort(files.begin(), files.end(),
              [](const WheelFileEntry& a, const WheelFileEntry& b) {
                  return a.wheel_path < b.wheel_path;
              });
    return files;
}

} // namespace yv::build_backend
