// yv-audit: разбор и оценка CVSS v3.0/v3.1/v4.0
#include "yv/audit.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace yv::audit {

namespace {

// Разделить строку по символу-разделителю
std::vector<std::string_view> split_sv(std::string_view s, char delim) {
    std::vector<std::string_view> parts;
    size_t start = 0;
    while (start <= s.size()) {
        size_t pos = s.find(delim, start);
        if (pos == std::string_view::npos) {
            parts.push_back(s.substr(start));
            break;
        }
        parts.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

// Разобрать вектор CVSS на словарь метрик key -> value (например, "AV" -> "N")
std::unordered_map<std::string, std::string> parse_metric_map(
    std::string_view vector) {
    std::unordered_map<std::string, std::string> out;
    auto parts = split_sv(vector, '/');
    for (auto part : parts) {
        if (part.empty()) continue;
        size_t colon = part.find(':');
        if (colon == std::string_view::npos || colon == 0 ||
            colon + 1 >= part.size()) {
            continue;
        }
        std::string key(part.substr(0, colon));
        std::string val(part.substr(colon + 1));
        out[std::move(key)] = std::move(val);
    }
    return out;
}

// Округление вверх до 1 знака после запятой (CVSS 3.1 Roundup)
double roundup_v31(double input) noexcept {
    int int_input = static_cast<int>(std::llround(input * 100000.0));
    if (int_input % 10000 == 0) {
        return static_cast<double>(int_input) / 100000.0;
    }
    return (std::floor(static_cast<double>(int_input) / 10000.0) + 1.0) / 10.0;
}

// ============================================================================
// Официальная таблица CVSS v4.0 MacroVector Lookup (FIRST cvss_lookup.js)
// ============================================================================

static const std::unordered_map<std::string_view, double>& cvss_v4_lookup() {
    static const std::unordered_map<std::string_view, double> kLookup = {
        {"000000", 10.0}, {"000001", 9.9}, {"000010", 9.8}, {"000011", 9.5},
        {"000020", 9.5},  {"000021", 9.2}, {"000100", 10.0}, {"000101", 9.6},
        {"000110", 9.3},  {"000111", 8.7}, {"000120", 9.1}, {"000121", 8.1},
        {"000200", 9.3},  {"000201", 9.0}, {"000210", 8.9}, {"000211", 8.0},
        {"000220", 8.1},  {"000221", 6.8}, {"001000", 9.8}, {"001001", 9.5},
        {"001010", 9.5},  {"001011", 9.2}, {"001020", 9.0}, {"001021", 8.4},
        {"001100", 9.3},  {"001101", 9.2}, {"001110", 8.9}, {"001111", 8.1},
        {"001120", 8.1},  {"001121", 6.5}, {"001200", 8.8}, {"001201", 8.0},
        {"001210", 7.8},  {"001211", 7.0}, {"001220", 6.9}, {"001221", 4.8},
        {"002001", 9.2},  {"002011", 8.2}, {"002021", 7.2}, {"002101", 7.9},
        {"002111", 6.9},  {"002121", 5.0}, {"002201", 6.9}, {"002211", 5.5},
        {"002221", 2.7},  {"010000", 9.9}, {"010001", 9.7}, {"010010", 9.5},
        {"010011", 9.2},  {"010020", 9.2}, {"010021", 8.5}, {"010100", 9.5},
        {"010101", 9.1},  {"010110", 9.0}, {"010111", 8.3}, {"010120", 8.4},
        {"010121", 7.1},  {"010200", 9.2}, {"010201", 8.1}, {"010210", 8.2},
        {"010211", 7.1},  {"010220", 7.2}, {"010221", 5.3}, {"011000", 9.5},
        {"011001", 9.3},  {"011010", 9.2}, {"011011", 8.5}, {"011020", 8.5},
        {"011021", 7.3},  {"011100", 9.2}, {"011101", 8.2}, {"011110", 8.0},
        {"011111", 7.2},  {"011120", 7.0}, {"011121", 5.9}, {"011200", 8.4},
        {"011201", 7.0},  {"011210", 7.1}, {"011211", 5.2}, {"011220", 5.0},
        {"011221", 3.0},  {"012001", 8.6}, {"012011", 7.5}, {"012021", 5.2},
        {"012101", 7.1},  {"012111", 5.2}, {"012121", 2.9}, {"012201", 6.3},
        {"012211", 2.9},  {"012221", 1.7}, {"100000", 9.8}, {"100001", 9.5},
        {"100010", 9.4},  {"100011", 8.7}, {"100020", 9.1}, {"100021", 8.1},
        {"100100", 9.4},  {"100101", 8.9}, {"100110", 8.6}, {"100111", 7.4},
        {"100120", 7.7},  {"100121", 6.4}, {"100200", 8.7}, {"100201", 7.5},
        {"100210", 7.4},  {"100211", 6.3}, {"100220", 6.3}, {"100221", 4.9},
        {"101000", 9.4},  {"101001", 8.9}, {"101010", 8.8}, {"101011", 7.7},
        {"101020", 7.6},  {"101021", 6.7}, {"101100", 8.6}, {"101101", 7.6},
        {"101110", 7.4},  {"101111", 5.8}, {"101120", 5.9}, {"101121", 5.0},
        {"101200", 7.2},  {"101201", 5.7}, {"101210", 5.7}, {"101211", 5.2},
        {"101220", 5.2},  {"101221", 2.5}, {"102001", 8.3}, {"102011", 7.0},
        {"102021", 5.4},  {"102101", 6.5}, {"102111", 5.8}, {"102121", 2.6},
        {"102201", 5.3},  {"102211", 2.1}, {"102221", 1.3}, {"110000", 9.5},
        {"110001", 9.0},  {"110010", 8.8}, {"110011", 7.6}, {"110020", 7.6},
        {"110021", 7.0},  {"110100", 9.0}, {"110101", 7.7}, {"110110", 7.5},
        {"110111", 6.2},  {"110120", 6.1}, {"110121", 5.3}, {"110200", 7.7},
        {"110201", 6.6},  {"110210", 6.8}, {"110211", 5.9}, {"110220", 5.2},
        {"110221", 3.0},  {"111000", 8.9}, {"111001", 7.8}, {"111010", 7.6},
        {"111011", 6.7},  {"111020", 6.2}, {"111021", 5.8}, {"111100", 7.4},
        {"111101", 5.9},  {"111110", 5.7}, {"111111", 5.7}, {"111120", 4.7},
        {"111121", 2.3},  {"111200", 6.1}, {"111201", 5.2}, {"111210", 5.7},
        {"111211", 2.9},  {"111220", 2.4}, {"111221", 1.6}, {"112001", 7.1},
        {"112011", 5.9},  {"112021", 3.0}, {"112101", 5.8}, {"112111", 2.6},
        {"112121", 1.5},  {"112201", 2.3}, {"112211", 1.3}, {"112221", 0.6},
        {"200000", 9.3},  {"200001", 8.7}, {"200010", 8.6}, {"200011", 7.2},
        {"200020", 7.5},  {"200021", 5.8}, {"200100", 8.6}, {"200101", 7.4},
        {"200110", 7.4},  {"200111", 6.1}, {"200120", 5.6}, {"200121", 3.4},
        {"200200", 7.0},  {"200201", 5.4}, {"200210", 5.2}, {"200211", 4.0},
        {"200220", 4.0},  {"200221", 2.2}, {"201000", 8.5}, {"201001", 7.5},
        {"201010", 7.4},  {"201011", 5.5}, {"201020", 6.2}, {"201021", 5.1},
        {"201100", 7.2},  {"201101", 5.7}, {"201110", 5.5}, {"201111", 4.1},
        {"201120", 4.6},  {"201121", 1.9}, {"201200", 5.3}, {"201201", 3.6},
        {"201210", 3.4},  {"201211", 1.9}, {"201220", 1.9}, {"201221", 0.8},
        {"202001", 6.4},  {"202011", 5.1}, {"202021", 2.0}, {"202101", 4.7},
        {"202111", 2.1},  {"202121", 1.1}, {"202201", 2.4}, {"202211", 0.9},
        {"202221", 0.4},  {"210000", 8.8}, {"210001", 7.5}, {"210010", 7.3},
        {"210011", 5.3},  {"210020", 6.0}, {"210021", 5.0}, {"210100", 7.3},
        {"210101", 5.5},  {"210110", 5.9}, {"210111", 4.0}, {"210120", 4.1},
        {"210121", 2.0},  {"210200", 5.4}, {"210201", 4.3}, {"210210", 4.5},
        {"210211", 2.2},  {"210220", 2.0}, {"210221", 1.1}, {"211000", 7.5},
        {"211001", 5.5},  {"211010", 5.8}, {"211011", 4.5}, {"211020", 4.0},
        {"211021", 2.1},  {"211100", 6.1}, {"211101", 5.1}, {"211110", 4.8},
        {"211111", 1.8},  {"211120", 2.0}, {"211121", 0.9}, {"211200", 4.6},
        {"211201", 1.8},  {"211210", 1.7}, {"211211", 0.7}, {"211220", 0.8},
        {"211221", 0.2},  {"212001", 5.3}, {"212011", 2.4}, {"212021", 1.4},
        {"212101", 2.4},  {"212111", 1.2}, {"212121", 0.5}, {"212201", 1.0},
        {"212211", 0.3},  {"212221", 0.1},
    };
    return kLookup;
}

// Получить значение метрики с учётом модификаторов и поведения по умолчанию (CVSS 4.0):
// E:X -> A, CR:X -> H, IR:X -> H, AR:X -> H; M<metric> переопределяет базовую метрику, если != X.
std::string get_metric(
    const std::unordered_map<std::string, std::string>& selected,
    const std::string& metric) {
    auto get_or = [&](const std::string& key, const std::string& def) -> std::string {
        auto it = selected.find(key);
        return it != selected.end() ? it->second : def;
    };

    if (metric == "E") {
        auto v = get_or("E", "X");
        return v == "X" ? "A" : v;
    }
    if (metric == "CR" || metric == "IR" || metric == "AR") {
        auto v = get_or(metric, "X");
        return v == "X" ? "H" : v;
    }

    auto mod_it = selected.find("M" + metric);
    if (mod_it != selected.end() && mod_it->second != "X") {
        return mod_it->second;
    }
    return get_or(metric, "N");
}

// Вычислить 6-знаковую строку MacroVector (CVSS 4.0)
std::string cvss_v4_macro_vector(
    const std::unordered_map<std::string, std::string>& s) {
    const auto av = get_metric(s, "AV");
    const auto pr = get_metric(s, "PR");
    const auto ui = get_metric(s, "UI");
    const auto ac = get_metric(s, "AC");
    const auto at = get_metric(s, "AT");
    const auto vc = get_metric(s, "VC");
    const auto vi = get_metric(s, "VI");
    const auto va = get_metric(s, "VA");
    const auto sc = get_metric(s, "SC");
    const auto si = get_metric(s, "SI");
    const auto sa = get_metric(s, "SA");
    const auto e  = get_metric(s, "E");
    const auto cr = get_metric(s, "CR");
    const auto ir = get_metric(s, "IR");
    const auto ar = get_metric(s, "AR");
    const auto msi = get_metric(s, "MSI");
    const auto msa = get_metric(s, "MSA");

    // EQ1
    int eq1 = 2;
    if (av == "N" && pr == "N" && ui == "N") {
        eq1 = 0;
    } else if ((av == "N" || pr == "N" || ui == "N") && av != "P") {
        eq1 = 1;
    }

    // EQ2
    int eq2 = (ac == "L" && at == "N") ? 0 : 1;

    // EQ3
    int eq3 = 2;
    if (vc == "H" && vi == "H") {
        eq3 = 0;
    } else if (vc == "H" || vi == "H" || va == "H") {
        eq3 = 1;
    }

    // EQ4
    int eq4 = 2;
    if (msi == "S" || msa == "S") {
        eq4 = 0;
    } else if (sc == "H" || si == "H" || sa == "H") {
        eq4 = 1;
    }

    // EQ5
    int eq5 = 2;
    if (e == "A") eq5 = 0;
    else if (e == "P") eq5 = 1;

    // EQ6
    int eq6 = ((cr == "H" && vc == "H") ||
               (ir == "H" && vi == "H") ||
               (ar == "H" && va == "H"))
                  ? 0
                  : 1;

    std::string res;
    res.push_back(static_cast<char>('0' + eq1));
    res.push_back(static_cast<char>('0' + eq2));
    res.push_back(static_cast<char>('0' + eq3));
    res.push_back(static_cast<char>('0' + eq4));
    res.push_back(static_cast<char>('0' + eq5));
    res.push_back(static_cast<char>('0' + eq6));
    return res;
}

// Получить список максимальных векторов для EQ (max_composed.js)
std::vector<std::string> cvss_v4_eq_maxes(const std::string& macro, int eq) {
    if (eq == 1) {
        char v = macro[0];
        if (v == '0') return {"AV:N/PR:N/UI:N/"};
        if (v == '1') {
            return {"AV:A/PR:N/UI:N/", "AV:N/PR:L/UI:N/",
                    "AV:N/PR:N/UI:P/"};
        }
        return {"AV:P/PR:N/UI:N/", "AV:A/PR:L/UI:P/"};
    }
    if (eq == 2) {
        char v = macro[1];
        if (v == '0') return {"AC:L/AT:N/"};
        return {"AC:H/AT:N/", "AC:L/AT:P/"};
    }
    if (eq == 3) {
        char v3 = macro[2];
        char v6 = macro[5];
        if (v3 == '0' && v6 == '0') {
            return {"VC:H/VI:H/VA:H/CR:H/IR:H/AR:H/"};
        }
        if (v3 == '0' && v6 == '1') {
            return {"VC:H/VI:H/VA:L/CR:M/IR:M/AR:H/",
                    "VC:H/VI:H/VA:H/CR:M/IR:M/AR:M/"};
        }
        if (v3 == '1' && v6 == '0') {
            return {"VC:L/VI:H/VA:H/CR:H/IR:H/AR:H/",
                    "VC:H/VI:L/VA:H/CR:H/IR:H/AR:H/"};
        }
        if (v3 == '1' && v6 == '1') {
            return {"VC:L/VI:H/VA:L/CR:H/IR:M/AR:H/",
                    "VC:L/VI:H/VA:H/CR:H/IR:M/AR:M/",
                    "VC:H/VI:L/VA:H/CR:M/IR:H/AR:M/",
                    "VC:H/VI:L/VA:L/CR:M/IR:H/AR:H/",
                    "VC:L/VI:L/VA:H/CR:H/IR:H/AR:M/"};
        }
        // v3 == '2' && v6 == '1'
        return {"VC:L/VI:L/VA:L/CR:H/IR:H/AR:H/"};
    }
    if (eq == 4) {
        char v = macro[3];
        if (v == '0') return {"SC:H/SI:S/SA:S/"};
        if (v == '1') return {"SC:H/SI:H/SA:H/"};
        return {"SC:L/SI:L/SA:L/"};
    }
    if (eq == 5) {
        char v = macro[4];
        if (v == '0') return {"E:A/"};
        if (v == '1') return {"E:P/"};
        return {"E:U/"};
    }
    return {};
}

// Извлечь значение метрики из вектора вида "AV:N/PR:N/UI:N/" (аналог extractValueMetric)
std::string extract_metric_value(std::string_view max_vec, std::string_view metric) {
    auto parts = split_sv(max_vec, '/');
    for (auto p : parts) {
        if (p.size() > metric.size() + 1 &&
            p.substr(0, metric.size()) == metric &&
            p[metric.size()] == ':') {
            return std::string(p.substr(metric.size() + 1));
        }
    }
    return {};
}

// Получить максимальную глубину EQ (max_severity.js)
double cvss_v4_max_severity(const std::string& macro) {
    int eq1 = macro[0] - '0';
    int eq2 = macro[1] - '0';
    int eq3 = macro[2] - '0';
    int eq4 = macro[3] - '0';
    int eq6 = macro[5] - '0';

    const double step = 0.1;
    double max_eq1 = (eq1 == 0 ? 1.0 : (eq1 == 1 ? 4.0 : 5.0)) * step;
    double max_eq2 = (eq2 == 0 ? 1.0 : 2.0) * step;
    double max_eq3eq6 = 1.0;
    if (eq3 == 0) {
        max_eq3eq6 = (eq6 == 0 ? 7.0 : 6.0) * step;
    } else if (eq3 == 1) {
        max_eq3eq6 = 8.0 * step;
    } else {
        max_eq3eq6 = 10.0 * step;
    }
    double max_eq4 = (eq4 == 0 ? 6.0 : (eq4 == 1 ? 5.0 : 4.0)) * step;
    (void)max_eq1;
    (void)max_eq2;
    (void)max_eq4;
    return max_eq3eq6;
}

// Привести значение к уровню метрики (CVSS 4.0)
double lookup_level(const std::unordered_map<std::string, double>& levels,
                    const std::string& key) {
    auto it = levels.find(key);
    return it != levels.end() ? it->second : 0.0;
}

} // namespace

// ============================================================================
// Публичные функции CVSS
// ============================================================================

Severity severity_from_score(double score) noexcept {
    if (score <= 0.0) return Severity::None;
    if (score < 4.0) return Severity::Low;
    if (score < 7.0) return Severity::Medium;
    if (score < 9.0) return Severity::High;
    return Severity::Critical;
}

std::optional<double> calculate_cvss_v3_base_score(std::string_view vector) noexcept {
    auto m = parse_metric_map(vector);

    auto get = [&m](const char* k) -> std::string {
        auto it = m.find(k);
        return it != m.end() ? it->second : "";
    };

    const std::string av = get("AV");
    const std::string ac = get("AC");
    const std::string pr = get("PR");
    const std::string ui = get("UI");
    const std::string scope = get("S");
    const std::string c = get("C");
    const std::string i = get("I");
    const std::string a = get("A");

    if (av.empty() || ac.empty() || pr.empty() || ui.empty() ||
        scope.empty() || c.empty() || i.empty() || a.empty()) {
        return std::nullopt;
    }

    const double av_w = av == "N" ? 0.85 : av == "A" ? 0.62 : av == "L" ? 0.55 : av == "P" ? 0.2 : -1.0;
    const double ac_w = ac == "L" ? 0.77 : ac == "H" ? 0.44 : -1.0;
    const double ui_w = ui == "N" ? 0.85 : ui == "R" ? 0.62 : -1.0;
    const bool scope_changed = scope == "C";
    if (scope != "U" && scope != "C") return std::nullopt;

    const double pr_w = pr == "N" ? 0.85
                        : pr == "L" ? (scope_changed ? 0.68 : 0.62)
                        : pr == "H" ? (scope_changed ? 0.50 : 0.27)
                                    : -1.0;
    const double c_w = c == "H" ? 0.56 : c == "L" ? 0.22 : c == "N" ? 0.0 : -1.0;
    const double i_w = i == "H" ? 0.56 : i == "L" ? 0.22 : i == "N" ? 0.0 : -1.0;
    const double a_w = a == "H" ? 0.56 : a == "L" ? 0.22 : a == "N" ? 0.0 : -1.0;

    if (av_w < 0 || ac_w < 0 || pr_w < 0 || ui_w < 0 ||
        c_w < 0 || i_w < 0 || a_w < 0) {
        return std::nullopt;
    }

    const double iss = 1.0 - ((1.0 - c_w) * (1.0 - i_w) * (1.0 - a_w));
    const double impact =
        scope_changed
            ? 7.52 * (iss - 0.029) - 3.25 * std::pow(iss - 0.02, 15.0)
            : 6.42 * iss;
    if (impact <= 0.0) return 0.0;

    const double exploitability = 8.22 * av_w * ac_w * pr_w * ui_w;
    if (scope_changed) {
        return roundup_v31(std::min(1.08 * (impact + exploitability), 10.0));
    }
    return roundup_v31(std::min(impact + exploitability, 10.0));
}

std::optional<double> calculate_cvss_v4_base_score(std::string_view vector) noexcept {
    auto s = parse_metric_map(vector);
    // В CVSS 4.0 обязательны базовые метрики AV, AC, AT, PR, UI, VC, VI, VA, SC, SI, SA
    static constexpr const char* kMandatory[] = {
        "AV", "AC", "AT", "PR", "UI", "VC", "VI", "VA", "SC", "SI", "SA"};
    for (const char* k : kMandatory) {
        if (!s.contains(k)) return std::nullopt;
    }

    // Сокращение: если нет воздействия на систему (все VC/VI/VA/SC/SI/SA == N), оценка 0.0
    if (get_metric(s, "VC") == "N" && get_metric(s, "VI") == "N" &&
        get_metric(s, "VA") == "N" && get_metric(s, "SC") == "N" &&
        get_metric(s, "SI") == "N" && get_metric(s, "SA") == "N") {
        return 0.0;
    }

    const std::string macro = cvss_v4_macro_vector(s);
    const auto& lookup = cvss_v4_lookup();
    auto score_it = lookup.find(macro);
    if (score_it == lookup.end()) return std::nullopt;
    double value = score_it->second;

    int eq1 = macro[0] - '0';
    int eq2 = macro[1] - '0';
    int eq3 = macro[2] - '0';
    int eq4 = macro[3] - '0';
    int eq5 = macro[4] - '0';
    int eq6 = macro[5] - '0';

    auto make_macro = [](int a, int b, int c, int d, int e, int f) {
        std::string r;
        r.push_back(static_cast<char>('0' + a));
        r.push_back(static_cast<char>('0' + b));
        r.push_back(static_cast<char>('0' + c));
        r.push_back(static_cast<char>('0' + d));
        r.push_back(static_cast<char>('0' + e));
        r.push_back(static_cast<char>('0' + f));
        return r;
    };

    auto lookup_opt = [&lookup](const std::string& key) -> std::optional<double> {
        auto it = lookup.find(key);
        if (it == lookup.end()) return std::nullopt;
        return it->second;
    };

    auto eq1_next = make_macro(eq1 + 1, eq2, eq3, eq4, eq5, eq6);
    auto eq2_next = make_macro(eq1, eq2 + 1, eq3, eq4, eq5, eq6);
    auto eq4_next = make_macro(eq1, eq2, eq3, eq4 + 1, eq5, eq6);
    auto eq5_next = make_macro(eq1, eq2, eq3, eq4, eq5 + 1, eq6);

    std::optional<double> score_eq3eq6_next;
    if (eq3 == 0 && eq6 == 0) {
        auto left = lookup_opt(make_macro(eq1, eq2, 0, eq4, eq5, 1));
        auto right = lookup_opt(make_macro(eq1, eq2, 1, eq4, eq5, 0));
        if (left && right) {
            score_eq3eq6_next = (*left > *right) ? left : right;
        } else if (left) {
            score_eq3eq6_next = left;
        } else {
            score_eq3eq6_next = right;
        }
    } else if (eq3 == 2 && eq6 == 1) {
        // 21 --> 32 (не существует)
        score_eq3eq6_next = lookup_opt(make_macro(eq1, eq2, 3, eq4, eq5, eq6 + 1));
    } else if (eq3 == 1 && eq6 == 0) {
        score_eq3eq6_next = lookup_opt(make_macro(eq1, eq2, 1, eq4, eq5, 1));
    } else {
        score_eq3eq6_next = lookup_opt(make_macro(eq1, eq2, eq3 + 1, eq4, eq5, eq6));
    }

    auto score_eq1_next = lookup_opt(eq1_next);
    auto score_eq2_next = lookup_opt(eq2_next);
    auto score_eq4_next = lookup_opt(eq4_next);
    auto score_eq5_next = lookup_opt(eq5_next);

    // Собираем все максимальные векторы для данного MacroVector
    auto eq1_maxes = cvss_v4_eq_maxes(macro, 1);
    auto eq2_maxes = cvss_v4_eq_maxes(macro, 2);
    auto eq3_eq6_maxes = cvss_v4_eq_maxes(macro, 3);
    auto eq4_maxes = cvss_v4_eq_maxes(macro, 4);
    auto eq5_maxes = cvss_v4_eq_maxes(macro, 5);

    const std::unordered_map<std::string, double> av_lv{{"N", 0.0}, {"A", 0.1}, {"L", 0.2}, {"P", 0.3}};
    const std::unordered_map<std::string, double> pr_lv{{"N", 0.0}, {"L", 0.1}, {"H", 0.2}};
    const std::unordered_map<std::string, double> ui_lv{{"N", 0.0}, {"P", 0.1}, {"A", 0.2}};
    const std::unordered_map<std::string, double> ac_lv{{"L", 0.0}, {"H", 0.1}};
    const std::unordered_map<std::string, double> at_lv{{"N", 0.0}, {"P", 0.1}};
    const std::unordered_map<std::string, double> vc_lv{{"H", 0.0}, {"L", 0.1}, {"N", 0.2}};
    const std::unordered_map<std::string, double> sc_lv{{"H", 0.1}, {"L", 0.2}, {"N", 0.3}};
    const std::unordered_map<std::string, double> si_lv{{"S", 0.0}, {"H", 0.1}, {"L", 0.2}, {"N", 0.3}};
    const std::unordered_map<std::string, double> cr_lv{{"H", 0.0}, {"M", 0.1}, {"L", 0.2}};

    const auto m_av = get_metric(s, "AV");
    const auto m_pr = get_metric(s, "PR");
    const auto m_ui = get_metric(s, "UI");
    const auto m_ac = get_metric(s, "AC");
    const auto m_at = get_metric(s, "AT");
    const auto m_vc = get_metric(s, "VC");
    const auto m_vi = get_metric(s, "VI");
    const auto m_va = get_metric(s, "VA");
    const auto m_sc = get_metric(s, "SC");
    const auto m_si = get_metric(s, "SI");
    const auto m_sa = get_metric(s, "SA");
    const auto m_cr = get_metric(s, "CR");
    const auto m_ir = get_metric(s, "IR");
    const auto m_ar = get_metric(s, "AR");

    double d_av = 0, d_pr = 0, d_ui = 0, d_ac = 0, d_at = 0;
    double d_vc = 0, d_vi = 0, d_va = 0, d_sc = 0, d_si = 0, d_sa = 0;
    double d_cr = 0, d_ir = 0, d_ar = 0;

    for (const auto& e1 : eq1_maxes) {
        for (const auto& e2 : eq2_maxes) {
            for (const auto& e3 : eq3_eq6_maxes) {
                for (const auto& e4 : eq4_maxes) {
                    for (const auto& e5 : eq5_maxes) {
                        std::string max_vec = e1 + e2 + e3 + e4 + e5;

                        d_av = lookup_level(av_lv, m_av) - lookup_level(av_lv, extract_metric_value(max_vec, "AV"));
                        d_pr = lookup_level(pr_lv, m_pr) - lookup_level(pr_lv, extract_metric_value(max_vec, "PR"));
                        d_ui = lookup_level(ui_lv, m_ui) - lookup_level(ui_lv, extract_metric_value(max_vec, "UI"));
                        d_ac = lookup_level(ac_lv, m_ac) - lookup_level(ac_lv, extract_metric_value(max_vec, "AC"));
                        d_at = lookup_level(at_lv, m_at) - lookup_level(at_lv, extract_metric_value(max_vec, "AT"));
                        d_vc = lookup_level(vc_lv, m_vc) - lookup_level(vc_lv, extract_metric_value(max_vec, "VC"));
                        d_vi = lookup_level(vc_lv, m_vi) - lookup_level(vc_lv, extract_metric_value(max_vec, "VI"));
                        d_va = lookup_level(vc_lv, m_va) - lookup_level(vc_lv, extract_metric_value(max_vec, "VA"));
                        d_sc = lookup_level(sc_lv, m_sc) - lookup_level(sc_lv, extract_metric_value(max_vec, "SC"));
                        d_si = lookup_level(si_lv, m_si) - lookup_level(si_lv, extract_metric_value(max_vec, "SI"));
                        d_sa = lookup_level(si_lv, m_sa) - lookup_level(si_lv, extract_metric_value(max_vec, "SA"));
                        d_cr = lookup_level(cr_lv, m_cr) - lookup_level(cr_lv, extract_metric_value(max_vec, "CR"));
                        d_ir = lookup_level(cr_lv, m_ir) - lookup_level(cr_lv, extract_metric_value(max_vec, "IR"));
                        d_ar = lookup_level(cr_lv, m_ar) - lookup_level(cr_lv, extract_metric_value(max_vec, "AR"));

                        bool any_neg = d_av < 0 || d_pr < 0 || d_ui < 0 ||
                                       d_ac < 0 || d_at < 0 ||
                                       d_vc < 0 || d_vi < 0 || d_va < 0 ||
                                       d_sc < 0 || d_si < 0 || d_sa < 0 ||
                                       d_cr < 0 || d_ir < 0 || d_ar < 0;
                        if (any_neg) continue;

                        // Нашли первый подходящий максимальный вектор
                        goto found_max_vector;
                    }
                }
            }
        }
    }
found_max_vector:

    const double dist_eq1 = d_av + d_pr + d_ui;
    const double dist_eq2 = d_ac + d_at;
    const double dist_eq3eq6 = d_vc + d_vi + d_va + d_cr + d_ir + d_ar;
    const double dist_eq4 = d_sc + d_si + d_sa;

    // Расчёт максимальной глубины (max_severity.js)
    const double step = 0.1;
    const double max_eq1 = (eq1 == 0 ? 1.0 : (eq1 == 1 ? 4.0 : 5.0)) * step;
    const double max_eq2 = (eq2 == 0 ? 1.0 : 2.0) * step;
    double max_eq3eq6 = 1.0;
    if (eq3 == 0) max_eq3eq6 = (eq6 == 0 ? 7.0 : 6.0) * step;
    else if (eq3 == 1) max_eq3eq6 = 8.0 * step;
    else max_eq3eq6 = 10.0 * step;
    const double max_eq4 = (eq4 == 0 ? 6.0 : (eq4 == 1 ? 5.0 : 4.0)) * step;
    (void)cvss_v4_max_severity;

    int n_existing_lower = 0;
    double normalized_sum = 0.0;

    if (score_eq1_next) {
        ++n_existing_lower;
        normalized_sum += (value - *score_eq1_next) * (dist_eq1 / max_eq1);
    }
    if (score_eq2_next) {
        ++n_existing_lower;
        normalized_sum += (value - *score_eq2_next) * (dist_eq2 / max_eq2);
    }
    if (score_eq3eq6_next) {
        ++n_existing_lower;
        normalized_sum += (value - *score_eq3eq6_next) * (dist_eq3eq6 / max_eq3eq6);
    }
    if (score_eq4_next) {
        ++n_existing_lower;
        normalized_sum += (value - *score_eq4_next) * (dist_eq4 / max_eq4);
    }
    if (score_eq5_next) {
        ++n_existing_lower;
        // Для EQ5 доля всегда 0
    }

    const double mean_distance =
        (n_existing_lower == 0) ? 0.0
                                : (normalized_sum / static_cast<double>(n_existing_lower));
    value -= mean_distance;
    if (value < 0.0) value = 0.0;
    if (value > 10.0) value = 10.0;

    // Округление до одного знака после запятой (Math.round(value * 10) / 10)
    return std::floor(value * 10.0 + 0.5) / 10.0;
}

CvssScore parse_cvss(std::string_view vector) noexcept {
    CvssScore out;
    out.vector = std::string(vector);

    if (vector.empty()) return out;

    if (vector.starts_with("CVSS:4.0/") || vector == "CVSS:4.0") {
        out.version = "4.0";
        auto score = calculate_cvss_v4_base_score(vector);
        if (score) {
            out.base_score = *score;
            out.score = *score;
            out.base_severity = severity_from_score(*score);
        }
        return out;
    }

    if (vector.starts_with("CVSS:3.1/") || vector == "CVSS:3.1") {
        out.version = "3.1";
        auto score = calculate_cvss_v3_base_score(vector);
        if (score) {
            out.base_score = *score;
            out.score = *score;
            out.base_severity = severity_from_score(*score);
        }
        return out;
    }

    if (vector.starts_with("CVSS:3.0/") || vector == "CVSS:3.0") {
        out.version = "3.0";
        auto score = calculate_cvss_v3_base_score(vector);
        if (score) {
            out.base_score = *score;
            out.score = *score;
            out.base_severity = severity_from_score(*score);
        }
        return out;
    }

    // CVSS v2 или иной формат: извлекаем версию, если указана
    if (vector.starts_with("CVSS:2.0/") || vector.starts_with("AV:")) {
        out.version = "2.0";
        return out;
    }

    return out;
}

} // namespace yv::audit
