#include "yv/pep508.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <mutex>
#include <set>
#include <sstream>

namespace yv {

namespace {

std::string to_lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

/// Нормализованное имя extra по PEP 503.
std::string norm_extra(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    bool last_sep = false;
    for (char c : s) {
        char lc = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lc == '-' || lc == '_' || lc == '.') {
            if (!last_sep) {
                out.push_back('-');
                last_sep = true;
            }
        } else {
            out.push_back(lc);
            last_sep = false;
        }
    }
    return out;
}

/// Конъюнкция атомарных выражений (терм ДНФ).
/// Поддерживает алгебраическое упрощение версий через VersionRanges и фактов платформ.
struct Conjunction {
    std::vector<MarkerExpression> literals;
};

/// Дизъюнктивная нормальная форма: пустой вектор = FALSE; пустая конъюнкция = TRUE.
using Dnf = std::vector<Conjunction>;

/// Преобразовать версионный маркер в точный интервал VersionRanges (без PEP 440 prerelease-разрывов,
/// по семантике прямого сравнения версий в PEP 508 / uv-pep508 algebra.rs).
VersionRanges marker_spec_to_range(const VersionSpecifier& spec) {
    const auto& v = spec.get_version();
    switch (spec.get_operator()) {
        case Operator::LessThan:         return VersionRanges::strictly_upper_bounded(v);
        case Operator::LessThanEqual:    return VersionRanges::upper_bounded(v);
        case Operator::GreaterThan:      return VersionRanges::strictly_lower_bounded(v);
        case Operator::GreaterThanEqual: return VersionRanges::lower_bounded(v);
        case Operator::Equal:
        case Operator::ExactEqual:       return VersionRanges::singleton(v);
        case Operator::NotEqual:         return VersionRanges::singleton(v).complement();
        default:                         return VersionRanges::from_specifier(spec);
    }
}

/// Отрицание одного атомарного выражения в ДНФ.
Dnf negate_expr(const MarkerExpression& e) {
    switch (e.kind) {
        case MarkerExpression::Kind::Version: {
            // Отрицание спецификатора версии через точное дополнение VersionRanges
            auto comp = marker_spec_to_range(e.version_spec).complement();
            if (comp.is_empty()) return {};
            if (comp.is_full()) return {Conjunction{}};
            Dnf out;
            for (const auto& seg : comp.segments()) {
                Conjunction c;
                if (seg.lower.is_included()) {
                    c.literals.push_back(MarkerExpression::make_version(
                        e.version_key, VersionSpecifier::greater_than_equal_version(*seg.lower.version)));
                } else if (seg.lower.is_excluded()) {
                    c.literals.push_back(MarkerExpression::make_version(
                        e.version_key, VersionSpecifier::greater_than_version(*seg.lower.version)));
                }
                if (seg.upper.is_included()) {
                    c.literals.push_back(MarkerExpression::make_version(
                        e.version_key, VersionSpecifier::less_than_equal_version(*seg.upper.version)));
                } else if (seg.upper.is_excluded()) {
                    c.literals.push_back(MarkerExpression::make_version(
                        e.version_key, VersionSpecifier::less_than_version(*seg.upper.version)));
                }
                out.push_back(std::move(c));
            }
            return out;
        }
        case MarkerExpression::Kind::String: {
            MarkerExpression neg = e;
            if (auto nop = negate_marker_operator(e.string_operator)) {
                neg.string_operator = *nop;
            }
            return {Conjunction{{std::move(neg)}}};
        }
        case MarkerExpression::Kind::Extra: {
            MarkerExpression neg = e;
            neg.extra_operator = negate_extra_op(e.extra_operator);
            return {Conjunction{{std::move(neg)}}};
        }
        case MarkerExpression::Kind::List: {
            MarkerExpression neg = e;
            neg.list_operator = (e.list_operator == ContainerOperator::In)
                ? ContainerOperator::NotIn : ContainerOperator::In;
            return {Conjunction{{std::move(neg)}}};
        }
        case MarkerExpression::Kind::VersionIn: {
            MarkerExpression neg = e;
            neg.container_op = (e.container_op == ContainerOperator::In)
                ? ContainerOperator::NotIn : ContainerOperator::In;
            return {Conjunction{{std::move(neg)}}};
        }
    }
    return {Conjunction{}};
}

/// Проверка выполнимости конъюнкции с учётом VersionRanges, extras, и платформенных импликаций.
/// Возвращает false, если конъюнкция противоречива (UNSAT).
bool simplify_conjunction(Conjunction& conj) {
    // 1. Версионные интервалы по ключам (python_version и python_full_version объединяем)
    std::map<MarkerValueVersion, VersionRanges> ver_ranges;
    // 2. Равенства/неравенства для строковых маркеров (по нормализованному ключу)
    std::map<std::string, std::string> eq_str;
    std::map<std::string, std::set<std::string>> neq_str;
    // 3. Равенства/неравенства для extra
    std::set<std::string> req_extras;
    std::set<std::string> forb_extras;

    auto set_eq = [&](const std::string& key, const std::string& val) -> bool {
        auto it = eq_str.find(key);
        if (it != eq_str.end() && it->second != val) return false;
        if (neq_str[key].contains(val)) return false;
        eq_str[key] = val;
        return true;
    };
    auto set_neq = [&](const std::string& key, const std::string& val) -> bool {
        auto it = eq_str.find(key);
        if (it != eq_str.end() && it->second == val) return false;
        neq_str[key].insert(val);
        return true;
    };

    std::vector<MarkerExpression> kept;
    for (const auto& lit : conj.literals) {
        if (lit.kind == MarkerExpression::Kind::Version) {
            auto key = (lit.version_key == MarkerValueVersion::PythonVersion)
                ? MarkerValueVersion::PythonFullVersion : lit.version_key;
            auto it = ver_ranges.find(key);
            auto r = marker_spec_to_range(lit.version_spec);
            if (it == ver_ranges.end()) ver_ranges.emplace(key, std::move(r));
            else it->second = it->second.intersection(r);
            if (ver_ranges[key].is_empty()) return false;
            kept.push_back(lit);
        } else if (lit.kind == MarkerExpression::Kind::String) {
            std::string k(marker_string_normalized(lit.string_key));
            if (lit.string_key == MarkerValueString::ImplementationName) k = "implementation_name";
            std::string v = lit.string_value;
            if (lit.string_operator == MarkerOperator::Equal) {
                if (!set_eq(k, v)) return false;
            } else if (lit.string_operator == MarkerOperator::NotEqual) {
                if (!set_neq(k, v)) return false;
            }
            kept.push_back(lit);
        } else if (lit.kind == MarkerExpression::Kind::Extra) {
            std::string ex = norm_extra(lit.extra_name);
            if (lit.extra_operator == ExtraOperator::Equal) {
                if (forb_extras.contains(ex)) return false;
                req_extras.insert(ex);
            } else {
                if (req_extras.contains(ex)) return false;
                forb_extras.insert(ex);
            }
            kept.push_back(lit);
        } else {
            kept.push_back(lit);
        }
    }

    // Распространение платформенных фактов (паритет с upstream uv-pep508 algebra.rs)
    auto apply_implication = [&](const std::string& k1, const std::string& v1,
                                 const std::string& k2, const std::string& v2) -> bool {
        auto it = eq_str.find(k1);
        if (it != eq_str.end() && it->second == v1) {
            if (!set_eq(k2, v2)) return false;
        }
        return true;
    };
    if (!apply_implication("sys_platform", "win32", "os_name", "nt")) return false;
    if (!apply_implication("sys_platform", "win32", "platform_system", "Windows")) return false;
    if (!apply_implication("os_name", "nt", "sys_platform", "win32")) return false;
    if (!apply_implication("os_name", "nt", "platform_system", "Windows")) return false;
    if (!apply_implication("platform_system", "Windows", "os_name", "nt")) return false;
    if (!apply_implication("sys_platform", "darwin", "os_name", "posix")) return false;
    if (!apply_implication("sys_platform", "darwin", "platform_system", "Darwin")) return false;
    if (!apply_implication("platform_system", "Darwin", "sys_platform", "darwin")) return false;
    if (!apply_implication("platform_system", "Darwin", "os_name", "posix")) return false;
    if (!apply_implication("sys_platform", "linux", "os_name", "posix")) return false;
    if (!apply_implication("sys_platform", "linux", "platform_system", "Linux")) return false;
    if (!apply_implication("platform_system", "Linux", "sys_platform", "linux")) return false;
    if (!apply_implication("platform_system", "Linux", "os_name", "posix")) return false;

    // Проверка противоречий с уже заданными неравенствами после импликаций
    for (const auto& [k, v] : eq_str) {
        if (neq_str[k].contains(v)) return false;
    }

    // Удаление дубликатов литералов и поглощённых версионных ограничений
    std::vector<MarkerExpression> deduped;
    std::set<std::string> seen;
    for (const auto& lit : kept) {
        // Если для этого версионного ключа интервал полностью покрывается, перестроим позже
        std::string s = lit.to_string();
        if (seen.insert(s).second) deduped.push_back(lit);
    }

    // Убираем избыточные версионные литералы, если есть более строгий (например >=3.8 и >=3.10 -> >=3.10)
    std::vector<MarkerExpression> final_lits;
    for (const auto& lit : deduped) {
        if (lit.kind == MarkerExpression::Kind::Version) {
            auto key = (lit.version_key == MarkerValueVersion::PythonVersion)
                ? MarkerValueVersion::PythonFullVersion : lit.version_key;
            // Проверяем, не избыточен ли этот литерал по сравнению с остальными в той же группе
            VersionRanges others = VersionRanges::full();
            bool has_other = false;
            for (const auto& o : deduped) {
                if (&o == &lit || o.kind != MarkerExpression::Kind::Version) continue;
                auto ok = (o.version_key == MarkerValueVersion::PythonVersion)
                    ? MarkerValueVersion::PythonFullVersion : o.version_key;
                if (ok == key) {
                    others = others.intersection(marker_spec_to_range(o.version_spec));
                    has_other = true;
                }
            }
            if (has_other && others.is_subset(marker_spec_to_range(lit.version_spec))) {
                // Поглощён более строгими ограничениями
                auto mine = marker_spec_to_range(lit.version_spec);
                if (mine != others) continue;
            }
        }
        final_lits.push_back(lit);
    }

    conj.literals = std::move(final_lits);
    return true;
}

/// Упрощение ДНФ: удаление противоречивых термов, поглощение, проверка версионных тавтологий.
void normalize_dnf(Dnf& dnf) {
    Dnf valid;
    for (auto& c : dnf) {
        if (simplify_conjunction(c)) {
            if (c.literals.empty()) {
                // Пустая конъюнкция означает TRUE — вся ДНФ истинна
                dnf = {Conjunction{}};
                return;
            }
            valid.push_back(std::move(c));
        }
    }
    dnf = std::move(valid);
    if (dnf.empty()) return;

    // Проверка тавтологии для дизъюнкции однопеременных версионных ограничений (e.g. <3.8 or >=3.8)
    for (MarkerValueVersion vk : {MarkerValueVersion::PythonFullVersion,
                                  MarkerValueVersion::ImplementationVersion}) {
        VersionRanges union_r = VersionRanges::empty();
        for (const auto& c : dnf) {
            if (c.literals.size() == 1 && c.literals[0].kind == MarkerExpression::Kind::Version) {
                auto k = (c.literals[0].version_key == MarkerValueVersion::PythonVersion)
                    ? MarkerValueVersion::PythonFullVersion : c.literals[0].version_key;
                if (k == vk) {
                    union_r = union_r.union_with(marker_spec_to_range(c.literals[0].version_spec));
                }
            }
        }
        if (union_r.is_full()) {
            dnf = {Conjunction{}};
            return;
        }
    }

    // Проверка тавтологии A or !A по простым строковым / extra литералам
    for (size_t i = 0; i < dnf.size(); ++i) {
        if (dnf[i].literals.size() != 1) continue;
        const auto& a = dnf[i].literals[0];
        for (size_t j = i + 1; j < dnf.size(); ++j) {
            if (dnf[j].literals.size() != 1) continue;
            const auto& b = dnf[j].literals[0];
            if (a.kind == MarkerExpression::Kind::String && b.kind == MarkerExpression::Kind::String &&
                marker_string_normalized(a.string_key) == marker_string_normalized(b.string_key) &&
                a.string_value == b.string_value &&
                negate_marker_operator(a.string_operator) == b.string_operator) {
                dnf = {Conjunction{}};
                return;
            }
            if (a.kind == MarkerExpression::Kind::Extra && b.kind == MarkerExpression::Kind::Extra &&
                norm_extra(a.extra_name) == norm_extra(b.extra_name) &&
                negate_extra_op(a.extra_operator) == b.extra_operator) {
                dnf = {Conjunction{}};
                return;
            }
        }
    }

    // Удаление дублирующихся конъюнкций
    Dnf uniq;
    std::set<std::string> seen;
    for (auto& c : dnf) {
        std::sort(c.literals.begin(), c.literals.end(),
                  [](const MarkerExpression& a, const MarkerExpression& b) {
                      return a.to_string() < b.to_string();
                  });
        std::string key;
        for (const auto& l : c.literals) { key += l.to_string(); key.push_back('\x1f'); }
        if (seen.insert(key).second) uniq.push_back(std::move(c));
    }
    dnf = std::move(uniq);
}

Dnf dnf_and(const Dnf& a, const Dnf& b) {
    if (a.empty() || b.empty()) return {};
    Dnf out;
    for (const auto& ca : a) {
        for (const auto& cb : b) {
            Conjunction merged;
            merged.literals.reserve(ca.literals.size() + cb.literals.size());
            merged.literals.insert(merged.literals.end(), ca.literals.begin(), ca.literals.end());
            merged.literals.insert(merged.literals.end(), cb.literals.begin(), cb.literals.end());
            out.push_back(std::move(merged));
        }
    }
    normalize_dnf(out);
    return out;
}

Dnf dnf_or(const Dnf& a, const Dnf& b) {
    Dnf out = a;
    out.insert(out.end(), b.begin(), b.end());
    normalize_dnf(out);
    return out;
}

Dnf dnf_not(const Dnf& a) {
    if (a.empty()) return {Conjunction{}}; // !FALSE = TRUE
    Dnf acc = {Conjunction{}}; // TRUE
    for (const auto& c : a) {
        if (c.literals.empty()) return {}; // !TRUE = FALSE
        Dnf term_neg;
        for (const auto& lit : c.literals) {
            term_neg = dnf_or(term_neg, negate_expr(lit));
        }
        acc = dnf_and(acc, term_neg);
        if (acc.empty()) break;
    }
    return acc;
}

std::string dnf_canonical_key(const Dnf& dnf) {
    if (dnf.empty()) return "<FALSE>";
    if (dnf.size() == 1 && dnf[0].literals.empty()) return "<TRUE>";
    std::vector<std::string> parts;
    parts.reserve(dnf.size());
    for (const auto& c : dnf) {
        std::ostringstream oss;
        for (size_t i = 0; i < c.literals.size(); ++i) {
            if (i > 0) oss << " and ";
            oss << c.literals[i].to_string();
        }
        parts.push_back(oss.str());
    }
    std::sort(parts.begin(), parts.end());
    std::ostringstream out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) out << " or ";
        if (parts.size() > 1 && parts[i].find(" and ") != std::string::npos) {
            out << '(' << parts[i] << ')';
        } else {
            out << parts[i];
        }
    }
    return out.str();
}

/// Потокобезопасное хранилище интернированных канонических ДНФ.
struct MarkerStore {
    std::mutex mu;
    std::vector<Dnf> nodes;
    std::unordered_map<std::string, uint64_t> by_key;

    MarkerStore() {
        // id 0 = TRUE, id 1 = FALSE
        nodes.push_back(Dnf{Conjunction{}});
        nodes.push_back(Dnf{});
        by_key["<TRUE>"] = 0;
        by_key["<FALSE>"] = 1;
    }

    uint64_t intern(Dnf dnf) {
        normalize_dnf(dnf);
        std::string key = dnf_canonical_key(dnf);
        std::lock_guard<std::mutex> lock(mu);
        auto it = by_key.find(key);
        if (it != by_key.end()) return it->second;
        uint64_t id = static_cast<uint64_t>(nodes.size());
        nodes.push_back(std::move(dnf));
        by_key.emplace(std::move(key), id);
        return id;
    }

    Dnf get(uint64_t id) {
        std::lock_guard<std::mutex> lock(mu);
        return nodes.at(id);
    }
};

MarkerStore& store() {
    static MarkerStore s;
    return s;
}

bool eval_expr(const MarkerExpression& e,
               const MarkerEnvironment& env,
               const std::vector<std::string>& extras,
               const std::vector<std::string>& groups) {
    switch (e.kind) {
        case MarkerExpression::Kind::Version:
            return e.version_spec.contains(env.get_version(e.version_key));
        case MarkerExpression::Kind::VersionIn: {
            const auto& v = env.get_version(e.version_key);
            bool found = std::find(e.version_list.begin(), e.version_list.end(), v) != e.version_list.end();
            return e.container_op == ContainerOperator::In ? found : !found;
        }
        case MarkerExpression::Kind::String: {
            std::string lhs(env.get_string(e.string_key));
            std::string rhs = e.string_value;
            switch (e.string_operator) {
                case MarkerOperator::Equal:        return lhs == rhs;
                case MarkerOperator::NotEqual:     return lhs != rhs;
                case MarkerOperator::LessThan:     return lhs < rhs;
                case MarkerOperator::LessEqual:    return lhs <= rhs;
                case MarkerOperator::GreaterThan:  return lhs > rhs;
                case MarkerOperator::GreaterEqual: return lhs >= rhs;
                case MarkerOperator::In:           return rhs.find(lhs) != std::string::npos;
                case MarkerOperator::NotIn:        return rhs.find(lhs) == std::string::npos;
                case MarkerOperator::Contains:     return lhs.find(rhs) != std::string::npos;
                case MarkerOperator::NotContains:  return lhs.find(rhs) == std::string::npos;
                default: return false;
            }
        }
        case MarkerExpression::Kind::Extra: {
            std::string target = norm_extra(e.extra_name);
            bool found = std::any_of(extras.begin(), extras.end(),
                                     [&](const std::string& x) { return norm_extra(x) == target; });
            return e.extra_operator == ExtraOperator::Equal ? found : !found;
        }
        case MarkerExpression::Kind::List: {
            const auto& container = (e.list_key == MarkerValueList::DependencyGroups) ? groups : extras;
            std::string target = norm_extra(e.list_value);
            bool found = std::any_of(container.begin(), container.end(),
                                     [&](const std::string& x) { return norm_extra(x) == target; });
            return e.list_operator == ContainerOperator::In ? found : !found;
        }
    }
    return false;
}

} // namespace

// ============================================================
// Методы MarkerTree
// ============================================================

MarkerTree MarkerTree::expression(const MarkerExpression& expr) {
    return MarkerTree(store().intern(Dnf{Conjunction{{expr}}}));
}

MarkerTree MarkerTree::negate() const {
    return MarkerTree(store().intern(dnf_not(store().get(id_))));
}

void MarkerTree::and_with(const MarkerTree& other) {
    if (is_false() || other.is_true()) return;
    if (is_true()) { id_ = other.id_; return; }
    if (other.is_false()) { id_ = false_id(); return; }
    id_ = store().intern(dnf_and(store().get(id_), store().get(other.id_)));
}

void MarkerTree::or_with(const MarkerTree& other) {
    if (is_true() || other.is_false()) return;
    if (is_false()) { id_ = other.id_; return; }
    if (other.is_true()) { id_ = true_id(); return; }
    id_ = store().intern(dnf_or(store().get(id_), store().get(other.id_)));
}

bool MarkerTree::is_disjoint(const MarkerTree& other) const {
    return and_tree(other).is_false();
}

bool MarkerTree::implies(const MarkerTree& other) const {
    return and_tree(other.negate()).is_false();
}

MarkerTree MarkerTree::simplify_extras(const std::vector<std::string>& extras) const {
    std::set<std::string> norm;
    for (const auto& e : extras) norm.insert(norm_extra(e));
    Dnf dnf = store().get(id_);
    Dnf out;
    for (const auto& c : dnf) {
        Conjunction nc;
        bool dead = false;
        for (const auto& l : c.literals) {
            if (l.kind == MarkerExpression::Kind::Extra && norm.contains(norm_extra(l.extra_name))) {
                if (l.extra_operator == ExtraOperator::NotEqual) { dead = true; break; }
                continue; // Extra == активный extra -> TRUE
            }
            nc.literals.push_back(l);
        }
        if (!dead) out.push_back(std::move(nc));
    }
    return MarkerTree(store().intern(std::move(out)));
}

MarkerTree MarkerTree::simplify_not_extras(const std::vector<std::string>& extras) const {
    std::set<std::string> norm;
    for (const auto& e : extras) norm.insert(norm_extra(e));
    Dnf dnf = store().get(id_);
    Dnf out;
    for (const auto& c : dnf) {
        Conjunction nc;
        bool dead = false;
        for (const auto& l : c.literals) {
            if (l.kind == MarkerExpression::Kind::Extra && norm.contains(norm_extra(l.extra_name))) {
                if (l.extra_operator == ExtraOperator::Equal) { dead = true; break; }
                continue; // Extra != отключённый extra -> TRUE
            }
            nc.literals.push_back(l);
        }
        if (!dead) out.push_back(std::move(nc));
    }
    return MarkerTree(store().intern(std::move(out)));
}

MarkerTree MarkerTree::simplify_python_versions(const std::optional<Version>& lower,
                                                const std::optional<Version>& upper) const {
    VersionRanges env_range = VersionRanges::full();
    if (lower) env_range = env_range.intersection(VersionRanges::lower_bounded(*lower));
    if (upper) env_range = env_range.intersection(VersionRanges::strictly_upper_bounded(*upper));
    Dnf dnf = store().get(id_);
    Dnf out;
    for (const auto& c : dnf) {
        Conjunction nc;
        bool dead = false;
        for (const auto& l : c.literals) {
            if (l.kind == MarkerExpression::Kind::Version &&
                (l.version_key == MarkerValueVersion::PythonVersion ||
                 l.version_key == MarkerValueVersion::PythonFullVersion)) {
                auto lr = marker_spec_to_range(l.version_spec);
                if (env_range.is_disjoint(lr)) { dead = true; break; }
                if (env_range.is_subset(lr)) continue; // Всегда выполняется в заданном диапазоне
            }
            nc.literals.push_back(l);
        }
        if (!dead) out.push_back(std::move(nc));
    }
    return MarkerTree(store().intern(std::move(out)));
}

MarkerTree MarkerTree::without_extras() const {
    Dnf dnf = store().get(id_);
    Dnf out;
    for (const auto& c : dnf) {
        Conjunction nc;
        for (const auto& l : c.literals) {
            if (l.kind != MarkerExpression::Kind::Extra) nc.literals.push_back(l);
        }
        out.push_back(std::move(nc));
    }
    return MarkerTree(store().intern(std::move(out)));
}

MarkerTree MarkerTree::only_extras() const {
    Dnf dnf = store().get(id_);
    Dnf out;
    for (const auto& c : dnf) {
        Conjunction nc;
        for (const auto& l : c.literals) {
            if (l.kind == MarkerExpression::Kind::Extra) nc.literals.push_back(l);
        }
        out.push_back(std::move(nc));
    }
    return MarkerTree(store().intern(std::move(out)));
}

std::vector<std::string> MarkerTree::top_level_extra_names() const {
    std::set<std::string> found;
    Dnf dnf = store().get(id_);
    for (const auto& c : dnf) {
        for (const auto& l : c.literals) {
            if (l.kind == MarkerExpression::Kind::Extra && l.extra_operator == ExtraOperator::Equal) {
                found.insert(norm_extra(l.extra_name));
            }
        }
    }
    return {found.begin(), found.end()};
}

std::optional<std::string> MarkerTree::top_level_extra_name() const {
    auto names = top_level_extra_names();
    if (names.size() == 1) return names[0];
    return std::nullopt;
}

bool MarkerTree::evaluate(const MarkerEnvironment& env,
                          const std::vector<std::string>& extras,
                          const std::vector<std::string>& groups) const {
    if (is_true()) return true;
    if (is_false()) return false;
    Dnf dnf = store().get(id_);
    for (const auto& c : dnf) {
        bool all_ok = true;
        for (const auto& l : c.literals) {
            if (!eval_expr(l, env, extras, groups)) { all_ok = false; break; }
        }
        if (all_ok) return true;
    }
    return false;
}

std::optional<std::string> MarkerTree::try_to_string() const {
    if (is_true()) return std::nullopt;
    if (is_false()) return "false";
    return dnf_canonical_key(store().get(id_));
}

MarkerTree MarkerTree::parse(std::string_view s) {
    return marker_parse::parse_markers(s, nullptr);
}

MarkerTree MarkerTree::parse_with_reporter(
    std::string_view s,
    std::function<void(std::string, std::string)> reporter) {
    return marker_parse::parse_markers(s, std::move(reporter));
}

} // namespace yv
