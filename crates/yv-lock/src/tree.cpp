// Рендеринг дерева зависимостей (`yv tree` / `uv tree`).

#include "yv/lock/operations.hpp"
#include "yv/lock/tree.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace yv::lock {

namespace {

std::string norm_name(std::string_view n) {
    return yv::PackageName(std::string(n)).as_str();
}

std::string format_size(std::uint64_t bytes) {
    static constexpr const char* units[] = {"B", "KiB", "MiB", "GiB"};
    double val = static_cast<double>(bytes);
    int u = 0;
    while (val >= 1024.0 && u < 3) {
        val /= 1024.0;
        ++u;
    }
    std::ostringstream oss;
    if (u == 0) {
        oss << bytes << " B";
    } else {
        oss.setf(std::ios::fixed);
        oss.precision(1);
        oss << val << " " << units[u];
    }
    return oss.str();
}

void evaluate_markers_fallback(const std::optional<std::string>& marker_str,
                               const yv::MarkerEnvironment& env,
                               const std::vector<std::string>& extras,
                               const std::vector<std::string>& groups,
                               bool& keep) {
    if (!marker_str.has_value() || marker_str->empty()) {
        keep = true;
        return;
    }
    try {
        auto tree = yv::MarkerTree::parse(*marker_str);
        keep = tree.evaluate(env, extras, groups);
    } catch (...) {
        const std::string& m = *marker_str;
        keep = true;
        if (m.find("sys_platform == 'win32'") != std::string::npos && env.sys_platform != "win32") keep = false;
        if (m.find("sys_platform == 'linux'") != std::string::npos && env.sys_platform != "linux") keep = false;
        if (m.find("sys_platform == 'darwin'") != std::string::npos && env.sys_platform != "darwin") keep = false;
    }
}

struct TreeBuilder {
    const Lock& lock;
    const TreeOptions& opt;

    std::unordered_map<std::string, std::vector<const Package*>> by_name;
    std::unordered_map<const Package*, std::vector<const Package*>> fwd_edges;
    std::unordered_map<const Package*, std::vector<const Package*>> rev_edges;
    std::unordered_set<const Package*> reachable_from_roots;

    explicit TreeBuilder(const Lock& l, const TreeOptions& o) : lock(l), opt(o) {
        for (const auto& pkg : lock.packages) {
            by_name[norm_name(pkg.name)].push_back(&pkg);
        }
        build_edges();
    }

    void compute_reachable(std::vector<const Package*>& roots) {
        std::vector<const Package*> stack;
        // В обратном режиме стартуем от всех локальных (корневых) пакетов lock-файла.
        for (const auto& pkg : lock.packages) {
            if (pkg.source.is_local() && pkg_passes_env(pkg)) {
                stack.push_back(&pkg);
                reachable_from_roots.insert(&pkg);
            }
        }
        (void)roots;
        while (!stack.empty()) {
            const Package* cur = stack.back();
            stack.pop_back();
            auto it = fwd_edges.find(cur);
            if (it == fwd_edges.end()) continue;
            for (const Package* nxt : it->second) {
                if (reachable_from_roots.insert(nxt).second) {
                    stack.push_back(nxt);
                }
            }
        }
    }

    bool pkg_passes_env(const Package& pkg) const {
        if (opt.universal || !opt.marker_env.has_value()) return true;
        if (pkg.resolution_markers.empty()) return true;
        for (const auto& rm : pkg.resolution_markers) {
            bool keep = true;
            evaluate_markers_fallback(rm, *opt.marker_env, opt.extras, opt.groups, keep);
            if (keep) return true;
        }
        return false;
    }

    const Package* resolve_dep(const Dependency& d) const {
        const std::string dn = norm_name(d.name);
        auto it = by_name.find(dn);
        if (it == by_name.end()) return nullptr;
        for (const Package* cand : it->second) {
            if (!pkg_passes_env(*cand)) continue;
            if (d.version.has_value() && cand->version != *d.version) continue;
            if (d.source.has_value() && !(cand->source == *d.source)) continue;
            return cand;
        }
        for (const Package* cand : it->second) {
            if (pkg_passes_env(*cand)) return cand;
        }
        return nullptr;
    }

    void add_edge(const Package* parent, const Dependency& dep) {
        if (!opt.universal && opt.marker_env.has_value()) {
            bool keep = true;
            evaluate_markers_fallback(dep.marker, *opt.marker_env, opt.extras, opt.groups, keep);
            if (!keep) return;
        }
        const Package* child = resolve_dep(dep);
        if (!child || child == parent) return;
        auto& vec = fwd_edges[parent];
        if (std::find(vec.begin(), vec.end(), child) == vec.end()) {
            vec.push_back(child);
        }
        auto& rvec = rev_edges[child];
        if (std::find(rvec.begin(), rvec.end(), parent) == rvec.end()) {
            rvec.push_back(parent);
        }
    }

    void build_edges() {
        for (const auto& pkg : lock.packages) {
            if (!pkg_passes_env(pkg)) continue;
            const Package* p = &pkg;
            for (const auto& dep : pkg.dependencies) add_edge(p, dep);
            for (const auto& [ex, deps] : pkg.optional_dependencies) {
                if (!opt.extras.empty()) {
                    bool wanted = false;
                    for (const auto& want : opt.extras) {
                        if (norm_name(want) == norm_name(ex)) { wanted = true; break; }
                    }
                    if (!wanted) continue;
                }
                for (const auto& dep : deps) add_edge(p, dep);
            }
            for (const auto& [grp, deps] : pkg.dev_dependencies) {
                if (opt.groups.empty()) continue;
                bool wanted = false;
                for (const auto& want : opt.groups) {
                    if (norm_name(want) == norm_name(grp)) { wanted = true; break; }
                }
                if (!wanted) continue;
                for (const auto& dep : deps) add_edge(p, dep);
            }
        }
        // Детерминированная сортировка рёбер
        for (auto& [k, vec] : fwd_edges) {
            std::sort(vec.begin(), vec.end(), [](const Package* a, const Package* b) {
                return *a < *b;
            });
        }
        for (auto& [k, vec] : rev_edges) {
            std::sort(vec.begin(), vec.end(), [](const Package* a, const Package* b) {
                return *a < *b;
            });
        }
    }

    std::string label_for(const Package* pkg, bool is_root) const {
        std::ostringstream oss;
        oss << norm_name(pkg->name) << " v" << pkg->version;
        if (!is_root && (pkg->source.is_editable() || pkg->source.is_directory() ||
                         pkg->source.is_virtual())) {
            if (pkg->source.is_editable()) {
                oss << " (editable " << pkg->source.value << ")";
            } else if (pkg->source.is_directory()) {
                oss << " (" << pkg->source.value << ")";
            }
        }
        if (opt.show_sizes) {
            std::uint64_t sz = 0;
            if (pkg->sdist.has_value() && pkg->sdist->size.has_value()) sz = *pkg->sdist->size;
            for (const auto& w : pkg->wheels) {
                if (w.size.has_value() && *w.size > sz) sz = *w.size;
            }
            oss << " [" << format_size(sz) << "]";
        }
        return oss.str();
    }

    std::vector<const Package*> select_roots() const {
        std::vector<const Package*> roots;

        // Явный фильтр --package
        if (!opt.packages.empty()) {
            for (const auto& pname : opt.packages) {
                const std::string pn = norm_name(pname);
                if (auto it = by_name.find(pn); it != by_name.end()) {
                    for (const Package* p : it->second) {
                        if (pkg_passes_env(*p) &&
                            std::find(roots.begin(), roots.end(), p) == roots.end()) {
                            roots.push_back(p);
                        }
                    }
                }
            }
            std::sort(roots.begin(), roots.end(), [](const Package* a, const Package* b) {
                return *a < *b;
            });
            return roots;
        }

        if (!opt.invert) {
            // В прямом режиме корни — локальные/virtual/editable пакеты.
            for (const auto& pkg : lock.packages) {
                if (pkg.source.is_local() && pkg_passes_env(pkg)) {
                    roots.push_back(&pkg);
                }
            }
            if (roots.empty()) {
                // Если локальных пакетов нет, верхние узлы — те, на которые никто не ссылается.
                for (const auto& pkg : lock.packages) {
                    if (!pkg_passes_env(pkg)) continue;
                    auto it_rev = rev_edges.find(&pkg);
                    if (it_rev == rev_edges.end() || it_rev->second.empty()) roots.push_back(&pkg);
                }
            }
        } else {
            // В обратном режиме корни — пакеты без входящих в прямом смысле (листья графа: никто от них не зависит),
            // либо если таковых нет — все пакеты.
            for (const auto& pkg : lock.packages) {
                if (!pkg_passes_env(pkg)) continue;
                auto it_fwd = fwd_edges.find(&pkg);
                if (it_fwd == fwd_edges.end() || it_fwd->second.empty()) roots.push_back(&pkg);
            }
            if (roots.empty()) {
                for (const auto& pkg : lock.packages) {
                    if (pkg_passes_env(pkg)) roots.push_back(&pkg);
                }
            }
        }

        std::sort(roots.begin(), roots.end(), [](const Package* a, const Package* b) {
            return *a < *b;
        });
        return roots;
    }

    bool is_root_pkg(const Package* p) const {
        return p->source.is_local();
    }

    void render_node(std::ostringstream& oss,
                     const Package* pkg,
                     const std::string& prefix,
                     bool is_last,
                     bool is_root,
                     std::size_t cur_depth,
                     std::unordered_set<std::string>& expanded,
                     std::set<const Package*>& ancestors,
                     bool& truncated) const {
        const std::string key = yv::lock::package_cache_key(*pkg);
        static const std::vector<const Package*> kEmptyEdges;
        const auto& edge_map = opt.invert ? rev_edges : fwd_edges;
        auto edge_it = edge_map.find(pkg);
        const auto& children = (edge_it != edge_map.end()) ? edge_it->second : kEmptyEdges;

        // Проверка дедупликации и отсечения по глубине
        bool already_expanded = !opt.no_dedupe && expanded.contains(key) && !children.empty();
        bool hit_depth = opt.depth.has_value() && cur_depth >= *opt.depth;

        if (!is_root) {
            oss << prefix << (is_last ? "└── " : "├── ") << label_for(pkg, false);
            if (already_expanded) {
                oss << " (*)";
            }
            oss << "\n";
        } else {
            oss << label_for(pkg, true) << "\n";
        }

        if (already_expanded || hit_depth || ancestors.contains(pkg)) {
            if (hit_depth && !children.empty()) truncated = true;
            return;
        }
        if (children.empty()) return;

        expanded.insert(key);
        ancestors.insert(pkg);

        const std::string child_prefix = is_root ? "" : prefix + (is_last ? "    " : "│   ");
        for (std::size_t i = 0; i < children.size(); ++i) {
            const Package* child = children[i];
            if (opt.prune && opt.invert && !reachable_from_roots.empty() &&
                !reachable_from_roots.contains(child) && !is_root_pkg(child)) {
                continue;
            }
            render_node(oss, child, child_prefix, i + 1 == children.size(), false,
                        cur_depth + 1, expanded, ancestors, truncated);
        }
        ancestors.erase(pkg);
    }
};

} // namespace

std::string render_tree(const Lock& lock, const TreeOptions& options, bool* truncated_out) {
    TreeBuilder builder(lock, options);
    auto roots = builder.select_roots();
    if (options.invert) {
        builder.compute_reachable(roots);
    }

    std::ostringstream oss;
    std::unordered_set<std::string> expanded;
    std::set<const Package*> ancestors;
    bool truncated = false;

    for (std::size_t i = 0; i < roots.size(); ++i) {
        builder.render_node(oss, roots[i], "", true, true, 0, expanded, ancestors, truncated);
    }

    if (truncated) {
        oss << "(truncated)\n";
    }
    if (truncated_out) {
        *truncated_out = truncated;
    }
    return oss.str();
}

std::string render_tree(const Lock& lock, const TreeOptions& options) {
    return render_tree(lock, options, nullptr);
}

} // namespace yv::lock
