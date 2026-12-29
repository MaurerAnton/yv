// Реализация ResolutionGraph: добавление/слияние узлов, топологическая сортировка,
// преобразование в yv::dist::Resolution и форматирование requirements.txt

#include "yv/resolver_types/resolution_graph.hpp"

#include <algorithm>
#include <functional>
#include <queue>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace yv::resolver {

void ResolutionGraph::add_node(ResolutionNode node) {
    // Если узел с таким же пакетом (включая extra/group/marker) и версией уже есть —
    // объединяем маркеры и рёбра (используется при универсальном форк-слиянии).
    for (auto& existing : nodes_) {
        if (existing.package == node.package && existing.version == node.version) {
            existing.markers = existing.markers.or_tree(node.markers);
            for (const auto& edge : node.edges) {
                bool found = false;
                for (auto& ex_edge : existing.edges) {
                    if (ex_edge.to == edge.to && ex_edge.specifier == edge.specifier) {
                        ex_edge.marker = ex_edge.marker.or_tree(edge.marker);
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    existing.edges.push_back(edge);
                }
            }
            if (existing.hashes.empty()) {
                existing.hashes = node.hashes;
            }
            return;
        }
    }
    nodes_.push_back(std::move(node));
}

const ResolutionNode* ResolutionGraph::find_node(const PubGrubPackage& pkg) const {
    for (const auto& n : nodes_) {
        if (n.package == pkg) {
            return &n;
        }
    }
    return nullptr;
}

std::vector<PubGrubPackage> ResolutionGraph::packages() const {
    std::vector<PubGrubPackage> result;
    result.reserve(nodes_.size());
    for (const auto& n : nodes_) {
        result.push_back(n.package);
    }
    return result;
}

std::vector<ResolutionEdge> ResolutionGraph::edges() const {
    std::vector<ResolutionEdge> result;
    for (const auto& n : nodes_) {
        for (const auto& e : n.edges) {
            result.push_back(e);
        }
    }
    return result;
}

std::vector<const ResolutionNode*> ResolutionGraph::topological_sort() const {
    // Строим индекс по базовому имени пакета (или строковому ключу для Root/Python)
    std::unordered_map<std::string, std::vector<std::size_t>> by_name;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        const auto& pkg = nodes_[i].package;
        std::string key = pkg.is_package() ? pkg.as_package().name.normalized() : pkg.to_string();
        by_name[key].push_back(i);
    }

    // Граф зависимостей на уровне базовых имён: from -> to означает "from зависит от to"
    std::unordered_map<std::string, std::unordered_set<std::string>> name_adj;
    for (const auto& node : nodes_) {
        if (!node.package.is_package()) continue;
        const std::string from_key = node.package.as_package().name.normalized();
        for (const auto& e : node.edges) {
            if (!e.to.is_package()) continue;
            const std::string to_key = e.to.as_package().name.normalized();
            if (to_key == from_key) continue;
            if (by_name.contains(to_key)) {
                name_adj[from_key].insert(to_key);
            }
        }
    }

    // Топосорт по обратному ребру to -> from (зависимость раньше зависимого)
    std::unordered_map<std::string, std::unordered_set<std::string>> rev_adj;
    std::unordered_map<std::string, int> rev_indeg;
    for (const auto& [k, _] : by_name) {
        rev_indeg[k] = 0;
    }
    for (const auto& [from_key, deps] : name_adj) {
        for (const auto& to_key : deps) {
            if (rev_adj[to_key].insert(from_key).second) {
                rev_indeg[from_key]++;
            }
        }
    }

    std::queue<std::string> q;
    for (const auto& [k, deg] : rev_indeg) {
        if (deg == 0) q.push(k);
    }

    std::vector<std::string> ordered_names;
    ordered_names.reserve(by_name.size());
    while (!q.empty()) {
        std::string cur = q.front();
        q.pop();
        ordered_names.push_back(cur);
        for (const auto& nxt : rev_adj[cur]) {
            if (--rev_indeg[nxt] == 0) {
                q.push(nxt);
            }
        }
    }

    // Если остались вершины из-за циклов — добавляем их в алфавитном порядке (детерминированно)
    std::vector<std::string> remaining;
    for (const auto& [k, _] : by_name) {
        if (std::find(ordered_names.begin(), ordered_names.end(), k) == ordered_names.end()) {
            remaining.push_back(k);
        }
    }
    std::sort(remaining.begin(), remaining.end());
    ordered_names.insert(ordered_names.end(), remaining.begin(), remaining.end());

    std::vector<const ResolutionNode*> result;
    result.reserve(nodes_.size());
    for (const auto& name : ordered_names) {
        auto& idxs = by_name[name];
        std::sort(idxs.begin(), idxs.end());
        for (std::size_t idx : idxs) {
            result.push_back(&nodes_[idx]);
        }
    }
    return result;
}

yv::dist::Resolution ResolutionGraph::to_dist_resolution() const {
    yv::dist::Resolution res;
    for (const auto& req : requirements_) {
        res.add_requirement(req);
    }
    for (const auto& node : nodes_) {
        if (!node.package.is_package()) continue;
        yv::dist::PackageId id = yv::dist::PackageId::from_package(
            node.package.as_package().name, node.version);
        if (node.dist.dist.is_built() == false && node.dist.dist.is_source() == false) {
            continue;
        }
        res.add_distribution(id, node.dist.dist);
    }
    return res;
}

std::string ResolutionGraph::format_requirements_txt(
    bool emit_hashes,
    bool emit_annotations,
    bool strip_extras,
    const std::set<yv::PackageName>& no_emit_packages) const {

    // Собираем входящие рёбра (кто требует данный пакет) для аннотаций `# via ...`
    std::unordered_map<std::string, std::set<std::string>> via_map;
    for (const auto& node : nodes_) {
        if (!node.package.is_package()) continue;
        const std::string from_name = node.package.as_package().name.normalized();
        for (const auto& edge : node.edges) {
            if (!edge.to.is_package()) continue;
            const std::string to_name = edge.to.as_package().name.normalized();
            // Пропускаем self-зависимости через extra
            if (from_name == to_name) continue;
            via_map[to_name].insert(from_name);
        }
    }

    // Группируем узлы по базовому имени пакета (версия + список extras + объединённый маркер)
    struct Agg {
        yv::PackageName name;
        yv::Version version;
        std::set<std::string> extras;
        yv::MarkerTree marker{yv::MarkerTree::TRUE()};
        std::vector<std::string> hashes;
        bool has_dist{false};
        std::string dist_url_or_name;

        bool operator<(const Agg& other) const {
            return name < other.name;
        }
    };

    using PkgVerKey = std::pair<yv::PackageName, yv::Version>;
    std::map<PkgVerKey, Agg> grouped;
    for (const auto& node : nodes_) {
        if (!node.package.is_package()) continue;
        const auto& pkg_data = node.package.as_package();
        if (no_emit_packages.contains(pkg_data.name)) continue;

        PkgVerKey key{pkg_data.name, node.version};
        auto it = grouped.find(key);
        if (it == grouped.end()) {
            Agg agg;
            agg.name = pkg_data.name;
            agg.version = node.version;
            agg.marker = node.markers;
            agg.hashes = node.hashes;
            agg.has_dist = true;
            it = grouped.emplace(std::move(key), std::move(agg)).first;
        }
        if (pkg_data.extra.has_value() && !strip_extras) {
            it->second.extras.insert(pkg_data.extra->as_str());
        }
        it->second.marker = it->second.marker.or_tree(node.markers);
        for (const auto& h : node.hashes) {
            if (std::find(it->second.hashes.begin(), it->second.hashes.end(), h) ==
                it->second.hashes.end()) {
                it->second.hashes.push_back(h);
            }
        }
    }

    // Сортируем по топологическому порядку с сохранением всех версий (для универсального форк-разрешения)
    std::vector<PkgVerKey> topo_keys;
    std::set<PkgVerKey> seen;
    for (const auto* n : topological_sort()) {
        if (!n->package.is_package()) continue;
        PkgVerKey key{n->package.as_package().name, n->version};
        if (grouped.contains(key) && seen.insert(key).second) {
            topo_keys.push_back(std::move(key));
        }
    }

    std::ostringstream out;
    for (const auto& key : topo_keys) {
        const auto& nm = key.first;
        const auto& agg = grouped.at(key);

        // Если пакет не имеет реального дистрибутива (синтетический тестовый) — всё равно выводим
        // спецификацию `name==version`
        std::ostringstream line;
        line << nm.as_str();
        if (!agg.extras.empty()) {
            line << "[";
            bool first = true;
            for (const auto& ex : agg.extras) {
                if (!first) line << ",";
                first = false;
                line << ex;
            }
            line << "]";
        }
        line << "==" << agg.version.to_string();

        if (!agg.marker.is_true()) {
            if (auto ms = agg.marker.try_to_string()) {
                line << " ; " << *ms;
            }
        }

        if (emit_hashes) {
            for (const auto& h : agg.hashes) {
                line << "\n    --hash=" << h;
            }
        }

        out << line.str() << "\n";

        if (emit_annotations) {
            auto via_it = via_map.find(nm.normalized());
            if (via_it != via_map.end() && !via_it->second.empty()) {
                bool first = true;
                for (const auto& parent : via_it->second) {
                    if (first) {
                        out << "    # via " << parent << "\n";
                        first = false;
                    } else {
                        out << "    #     " << parent << "\n";
                    }
                }
            }
        }
    }

    return out.str();
}

} // namespace yv::resolver
