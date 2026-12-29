// Реализация Conflicts, DependencyGroups, SupportedEnvironments, ResolverMarkerEnvironment

#include "yv/pypi_types/conflicts.hpp"

#include <toml.hpp>

#include <algorithm>
#include <map>
#include <queue>
#include <set>
#include <sstream>

namespace yv::pypi {

namespace {

std::string trim_s(std::string_view s) {
    std::size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    std::size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return std::string(s.substr(b, e - b));
}

// Разбор строки элемента конфликта: `group:<name>` или `<extra>`.
ConflictKind parse_conflict_kind_str(const std::string& raw) {
    std::string s = trim_s(raw);
    constexpr std::string_view kPrefix = "group:";
    if (s.size() > kPrefix.size() && s.compare(0, kPrefix.size(), kPrefix) == 0) {
        return ConflictKind::make_group(GroupName::parse(s.substr(kPrefix.size())));
    }
    return ConflictKind::make_extra(ExtraName::parse(s));
}

std::string serialize_conflict_kind(const ConflictKind& k) {
    if (k.is_group()) return "group:" + k.group.as_str();
    return k.extra.as_str();
}

} // namespace

// ============================================================================
// DependencyGroups
// ============================================================================

DependencyGroups DependencyGroups::from_pyproject_toml(std::string_view content) {
    DependencyGroups out;
    ::toml::value root;
    try {
        root = ::toml::parse_str(std::string(content));
    } catch (const std::exception&) {
        return out;
    }
    if (!root.is_table()) return out;
    const auto& tbl = root.as_table();
    auto dg_it = tbl.find("dependency-groups");
    if (dg_it == tbl.end() || !dg_it->second.is_table()) return out;

    for (const auto& [group_key, val] : dg_it->second.as_table()) {
        if (!val.is_array()) continue;
        std::vector<DependencyGroupSpecifier> specifiers;
        for (const auto& item : val.as_array()) {
            if (item.is_string()) {
                specifiers.push_back(DependencyGroupSpecifier::requirement(item.as_string()));
            } else if (item.is_table()) {
                const auto& m = item.as_table();
                if (auto inc = m.find("include-group");
                    inc != m.end() && inc->second.is_string()) {
                    specifiers.push_back(DependencyGroupSpecifier::include(inc->second.as_string()));
                }
            }
        }
        out.entries.emplace_back(GroupName::parse(group_key), std::move(specifiers));
    }
    return out;
}

// ============================================================================
// Conflicts::expand_transitive_group_includes
// ============================================================================

void Conflicts::expand_transitive_group_includes(const PackageName& package,
                                                 const DependencyGroups& groups) {
    // Проверяем наличие хотя бы одного группового конфликта и хотя бы одного include-group.
    bool has_group_conflict = false;
    for (const auto& set : sets_) {
        for (const auto& item : set.iter()) {
            if (item.kind.is_group()) {
                has_group_conflict = true;
                break;
            }
        }
        if (has_group_conflict) break;
    }
    if (!has_group_conflict) return;

    bool has_group_include = false;
    for (const auto& [gname, specs] : groups.entries) {
        (void)gname;
        for (const auto& spec : specs) {
            if (spec.kind == DependencyGroupSpecifier::Kind::IncludeGroup) {
                has_group_include = true;
                break;
            }
        }
        if (has_group_include) break;
    }
    if (!has_group_include) return;

    // Строим DAG групп: ребро included -> includer (как в апстриме uv).
    std::vector<GroupName> all_groups = groups.keys();
    std::map<GroupName, std::size_t> group_index;
    for (std::size_t i = 0; i < all_groups.size(); ++i) {
        group_index[all_groups[i]] = i;
    }

    // Канонические элементы (из явно заданных конфликтов) и начальный seed в каждом узле.
    std::vector<ConflictItem> canonical_items;
    std::map<std::string, std::size_t> canonical_idx;
    for (const auto& set : sets_) {
        for (const auto& item : set.iter()) {
            if (!item.kind.is_group()) continue;
            std::string key = item.to_string();
            if (canonical_idx.find(key) == canonical_idx.end()) {
                canonical_idx[key] = canonical_items.size();
                canonical_items.push_back(item);
            }
        }
    }

    const std::size_t n = all_groups.size();
    std::vector<std::set<std::size_t>> node_canonical(n); // индексы канонических элементов
    for (std::size_t i = 0; i < n; ++i) {
        ConflictItem g_item = ConflictItem::make_group(package, all_groups[i]);
        auto it = canonical_idx.find(g_item.to_string());
        if (it != canonical_idx.end()) {
            node_canonical[i].insert(it->second);
        }
    }

    // Построение ориентированного графа included -> includer.
    std::vector<std::vector<std::size_t>> adj(n);
    std::vector<std::size_t> indegree(n, 0);
    for (const auto& [group_name, specs] : groups.entries) {
        auto g_it = group_index.find(group_name);
        if (g_it == group_index.end()) continue;
        std::size_t includer = g_it->second;
        for (const auto& spec : specs) {
            if (spec.kind != DependencyGroupSpecifier::Kind::IncludeGroup) continue;
            auto inc_it = group_index.find(GroupName::parse(spec.include_group));
            if (inc_it == group_index.end()) continue;
            std::size_t included = inc_it->second;
            adj[included].push_back(includer);
            ++indegree[includer];
        }
    }

    // Топологический порядок (алгоритм Кана).
    std::queue<std::size_t> q;
    for (std::size_t i = 0; i < n; ++i) {
        if (indegree[i] == 0) q.push(i);
    }
    std::vector<std::size_t> topo;
    topo.reserve(n);
    while (!q.empty()) {
        std::size_t u = q.front();
        q.pop();
        topo.push_back(u);
        for (std::size_t v : adj[u]) {
            if (--indegree[v] == 0) q.push(v);
        }
    }
    if (topo.size() != n) {
        // Цикл в include-group — в апстриме операция прерывается без изменений.
        return;
    }

    // Подстановки: для каждого канонического элемента — множество заменяющих групповых элементов.
    std::map<std::size_t, std::set<ConflictItem>> substitutions;
    for (std::size_t u : topo) {
        if (node_canonical[u].empty()) continue;
        for (std::size_t v : adj[u]) {
            ConflictItem includer_item = ConflictItem::make_group(package, all_groups[v]);
            for (std::size_t cid : node_canonical[u]) {
                node_canonical[v].insert(cid);
                substitutions[cid].insert(includer_item);
            }
        }
    }

    // Исходные наборы конфликтов сохраняем в начале, добавленные сортируем без дубликатов.
    const std::size_t seeded = sets_.size();
    std::set<ConflictSet> all_sets(sets_.begin(), sets_.end());

    for (const auto& [cid, subs] : substitutions) {
        const ConflictItem& canonical = canonical_items[cid];
        std::vector<ConflictSet> snapshot(all_sets.begin(), all_sets.end());
        std::set<ConflictSet> new_sets;
        for (const auto& conflict_set : snapshot) {
            if (!conflict_set.contains_item(canonical)) continue;
            for (const auto& sub : subs) {
                // Не подставляем элемент, который уже входит в конфликтный набор (иначе размер сократится).
                if (conflict_set.contains_item(sub)) continue;
                ConflictSet replaced = conflict_set.replaced_item(canonical, sub);
                if (replaced.size() >= 2 && all_sets.find(replaced) == all_sets.end()) {
                    new_sets.insert(std::move(replaced));
                }
            }
        }
        all_sets.insert(new_sets.begin(), new_sets.end());
    }

    std::vector<ConflictSet> inferred(all_sets.begin(), all_sets.end());
    // Удаляем ровно первые seeded элементов (сохранённые в исходном порядке),
    // оставляя только новые транзитивно порождённые наборы в отсортированном порядке.
    std::set<ConflictSet> original_seed(sets_.begin(), sets_.end());
    for (const auto& s : inferred) {
        if (original_seed.find(s) == original_seed.end()) {
            sets_.push_back(s);
        }
    }
    (void)seeded;
}

// ============================================================================
// Conflicts TOML / JSON
// ============================================================================

Conflicts Conflicts::parse_toml_table(std::string_view toml_content) {
    Conflicts out;
    ::toml::value root;
    try {
        root = ::toml::parse_str(std::string(toml_content));
    } catch (const std::exception&) {
        return out;
    }
    if (!root.is_table()) return out;
    const auto& tbl = root.as_table();
    auto tool_it = tbl.find("tool");
    if (tool_it == tbl.end() || !tool_it->second.is_table()) return out;
    const auto& tool = tool_it->second.as_table();
    auto uv_it = tool.find("uv");
    if (uv_it == tool.end() || !uv_it->second.is_table()) return out;
    const auto& uv = uv_it->second.as_table();
    auto conflicts_it = uv.find("conflicts");
    if (conflicts_it == uv.end() || !conflicts_it->second.is_table()) return out;

    // Формат [tool.uv.conflicts]: { package-name = [ [ "extra1", "extra2" ], ... ] }
    for (const auto& [pkg_key, val] : conflicts_it->second.as_table()) {
        PackageName pkg = PackageName::parse(pkg_key);
        if (!val.is_array()) continue;
        for (const auto& set_val : val.as_array()) {
            if (!set_val.is_array()) continue;
            ConflictSet cset;
            for (const auto& item_val : set_val.as_array()) {
                if (item_val.is_string()) {
                    ConflictKind kind = parse_conflict_kind_str(item_val.as_string());
                    cset.push(ConflictItem(pkg, kind));
                }
            }
            out.push(std::move(cset));
        }
    }
    return out;
}

nlohmann::json Conflicts::to_json() const {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& set : sets_) {
        nlohmann::json set_arr = nlohmann::json::array();
        for (const auto& item : set.iter()) {
            nlohmann::json obj = nlohmann::json::object();
            obj["package"] = item.package.as_str();
            obj["kind"] = serialize_conflict_kind(item.kind);
            set_arr.push_back(std::move(obj));
        }
        arr.push_back(std::move(set_arr));
    }
    return arr;
}

Conflicts Conflicts::from_json(const nlohmann::json& j) {
    Conflicts out;
    if (!j.is_array()) return out;
    for (const auto& set_j : j) {
        if (!set_j.is_array()) continue;
        ConflictSet cset;
        for (const auto& item_j : set_j) {
            if (item_j.is_object() && item_j.contains("package") && item_j.contains("kind")) {
                PackageName pkg = PackageName::parse(item_j["package"].get<std::string>());
                ConflictKind kind = parse_conflict_kind_str(item_j["kind"].get<std::string>());
                cset.push(ConflictItem(std::move(pkg), std::move(kind)));
            } else if (item_j.is_string()) {
                // Упрощённый формат `pkg[extra]` или `pkg[group:dev]`.
                std::string s = item_j.get<std::string>();
                auto lb = s.find('[');
                auto rb = s.rfind(']');
                if (lb != std::string::npos && rb != std::string::npos && rb > lb) {
                    PackageName pkg = PackageName::parse(s.substr(0, lb));
                    ConflictKind kind = parse_conflict_kind_str(s.substr(lb + 1, rb - lb - 1));
                    cset.push(ConflictItem(std::move(pkg), std::move(kind)));
                }
            }
        }
        if (!cset.is_empty()) out.push(std::move(cset));
    }
    return out;
}

// ============================================================================
// SupportedEnvironments
// ============================================================================

SupportedEnvironments SupportedEnvironments::from_json(const nlohmann::json& j) {
    SupportedEnvironments out;
    if (j.is_string()) {
        out.markers.push_back(MarkerTree::parse(j.get<std::string>()));
    } else if (j.is_array()) {
        for (const auto& item : j) {
            if (item.is_string()) {
                out.markers.push_back(MarkerTree::parse(item.get<std::string>()));
            }
        }
    }
    return out;
}

nlohmann::json SupportedEnvironments::to_json() const {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& m : markers) {
        if (auto s = m.try_to_string()) {
            arr.push_back(*s);
        }
    }
    return arr;
}

// ============================================================================
// ResolverMarkerEnvironment
// ============================================================================

ResolverMarkerEnvironment ResolverMarkerEnvironment::from_marker_environment(
    const MarkerEnvironment& env) {
    ResolverMarkerEnvironment r;
    r.implementation_name = env.implementation_name;
    r.implementation_version = env.implementation_version.to_string();
    r.os_name = env.os_name;
    r.platform_machine = env.platform_machine;
    r.platform_python_implementation = env.platform_python_implementation;
    r.platform_release = env.platform_release;
    r.platform_system = env.platform_system;
    r.platform_version = env.platform_version;
    r.python_full_version = env.python_full_version.to_string();
    r.python_version = env.python_version.to_string();
    r.sys_platform = env.sys_platform;
    return r;
}

std::optional<MarkerEnvironment> ResolverMarkerEnvironment::to_marker_environment() const {
    MarkerEnvironmentBuilder b;
    b.implementation_name = implementation_name;
    b.implementation_version = implementation_version;
    b.os_name = os_name;
    b.platform_machine = platform_machine;
    b.platform_python_implementation = platform_python_implementation;
    b.platform_release = platform_release;
    b.platform_system = platform_system;
    b.platform_version = platform_version;
    b.python_full_version = python_full_version;
    b.python_version = python_version;
    b.sys_platform = sys_platform;
    return b.build();
}

std::string ResolverMarkerEnvironment::cache_key() const {
    std::ostringstream oss;
    oss << implementation_name << '|'
        << implementation_version << '|'
        << os_name << '|'
        << platform_machine << '|'
        << platform_python_implementation << '|'
        << platform_release << '|'
        << platform_system << '|'
        << platform_version << '|'
        << python_full_version << '|'
        << python_version << '|'
        << sys_platform;
    return oss.str();
}

nlohmann::json ResolverMarkerEnvironment::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    j["implementation_name"] = implementation_name;
    j["implementation_version"] = implementation_version;
    j["os_name"] = os_name;
    j["platform_machine"] = platform_machine;
    j["platform_python_implementation"] = platform_python_implementation;
    j["platform_release"] = platform_release;
    j["platform_system"] = platform_system;
    j["platform_version"] = platform_version;
    j["python_full_version"] = python_full_version;
    j["python_version"] = python_version;
    j["sys_platform"] = sys_platform;
    return j;
}

ResolverMarkerEnvironment ResolverMarkerEnvironment::from_json(const nlohmann::json& j) {
    ResolverMarkerEnvironment r;
    if (!j.is_object()) return r;
    auto read_s = [&](const char* key, std::string& dst) {
        if (auto it = j.find(key); it != j.end() && it->is_string()) {
            dst = it->get<std::string>();
        }
    };
    read_s("implementation_name", r.implementation_name);
    read_s("implementation_version", r.implementation_version);
    read_s("os_name", r.os_name);
    read_s("platform_machine", r.platform_machine);
    read_s("platform_python_implementation", r.platform_python_implementation);
    read_s("platform_release", r.platform_release);
    read_s("platform_system", r.platform_system);
    read_s("platform_version", r.platform_version);
    read_s("python_full_version", r.python_full_version);
    read_s("python_version", r.python_version);
    read_s("sys_platform", r.sys_platform);
    return r;
}

} // namespace yv::pypi
