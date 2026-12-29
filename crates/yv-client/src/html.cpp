// yv-client/html.cpp: парсеры PEP 503 HTML, PEP 691 JSON и URL .metadata sidecar.

#include "yv/client/html.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace yv::client {

namespace {

char lower_char(char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

std::string lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(lower_char(c));
    return out;
}

std::string_view trim_sv(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

bool is_name_char(char c) {
    return !std::isspace(static_cast<unsigned char>(c)) && c != '=' && c != '>' && c != '/' && c != '<';
}

std::string decode_html_entities(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            auto semi = s.find(';', i + 1);
            if (semi != std::string_view::npos && semi - i <= 8) {
                std::string_view ent = s.substr(i + 1, semi - i - 1);
                if (ent == "amp") { out.push_back('&'); i = semi; continue; }
                if (ent == "lt")  { out.push_back('<'); i = semi; continue; }
                if (ent == "gt")  { out.push_back('>'); i = semi; continue; }
                if (ent == "quot") { out.push_back('"'); i = semi; continue; }
                if (ent == "apos" || ent == "#39") { out.push_back('\''); i = semi; continue; }
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string resolve_url(std::string_view base_raw, std::string_view href) {
    std::string_view h = trim_sv(href);
    if (h.empty()) return {};
    if (h.starts_with("http://") || h.starts_with("https://") || h.starts_with("file://")) {
        return std::string(h);
    }
    if (base_raw.empty()) {
        return std::string(h);
    }
    try {
        yv::DisplaySafeUrl base = yv::DisplaySafeUrl::parse_relaxed(base_raw);
        return base.join(h).to_raw_string();
    } catch (...) {
        return std::string(h);
    }
}

/// Разделить URL на часть без fragment и сам fragment.
std::pair<std::string_view, std::string_view> split_fragment(std::string_view url) {
    auto hash = url.find('#');
    if (hash == std::string_view::npos) return {url, {}};
    return {url.substr(0, hash), url.substr(hash + 1)};
}

} // namespace

// ============================================================
// HtmlTag и парсер HTML-тегов
// ============================================================

std::optional<std::string_view> HtmlTag::attr_value(std::string_view attr_name) const {
    std::string target = lower_ascii(attr_name);
    for (const auto& [k, v] : attributes) {
        if (k == target) {
            if (v.has_value()) return *v;
            return std::string_view{};  // булев атрибут присутствует (пустое значение)
        }
    }
    return std::nullopt;
}

bool HtmlTag::has_attr(std::string_view attr_name) const {
    std::string target = lower_ascii(attr_name);
    for (const auto& [k, v] : attributes) {
        if (k == target) return true;
    }
    return false;
}

std::vector<HtmlTag> parse_html_tags(std::string_view html) {
    std::vector<HtmlTag> tags;
    std::size_t i = 0;
    const std::size_t n = html.size();

    while (i < n) {
        auto lt = html.find('<', i);
        if (lt == std::string_view::npos) break;
        i = lt + 1;
        if (i >= n) break;

        // Пропускаем комментарии <!-- ... -->, объявления <!DOCTYPE ...> и <?...?>
        if (html[i] == '!' || html[i] == '?') {
            if (html.substr(i, 3) == "!--") {
                auto end = html.find("-->", i + 3);
                i = (end == std::string_view::npos) ? n : end + 3;
            } else {
                auto gt = html.find('>', i + 1);
                i = (gt == std::string_view::npos) ? n : gt + 1;
            }
            continue;
        }

        // Закрывающий тег </...>
        if (html[i] == '/') {
            auto gt = html.find('>', i + 1);
            i = (gt == std::string_view::npos) ? n : gt + 1;
            continue;
        }

        // Читаем имя тега
        std::size_t name_start = i;
        while (i < n && (std::isalnum(static_cast<unsigned char>(html[i])) || html[i] == '-' || html[i] == ':' || html[i] == '_')) {
            ++i;
        }
        if (i == name_start) continue;

        HtmlTag tag;
        tag.name = lower_ascii(html.substr(name_start, i - name_start));

        // Разбираем атрибуты до '>'
        while (i < n) {
            while (i < n && std::isspace(static_cast<unsigned char>(html[i]))) ++i;
            if (i >= n) break;
            if (html[i] == '>') {
                ++i;
                break;
            }
            if (html[i] == '/' && i + 1 < n && html[i + 1] == '>') {
                i += 2;
                break;
            }
            if (html[i] == '/') {
                ++i;
                continue;
            }

            // Имя атрибута
            std::size_t attr_start = i;
            while (i < n && is_name_char(html[i])) ++i;
            if (i == attr_start) {
                ++i;
                continue;
            }
            std::string attr_name = lower_ascii(html.substr(attr_start, i - attr_start));

            while (i < n && std::isspace(static_cast<unsigned char>(html[i]))) ++i;
            if (i < n && html[i] == '=') {
                ++i;
                while (i < n && std::isspace(static_cast<unsigned char>(html[i]))) ++i;
                std::string value;
                if (i < n && (html[i] == '"' || html[i] == '\'')) {
                    char quote = html[i++];
                    std::size_t val_start = i;
                    while (i < n && html[i] != quote) ++i;
                    value = decode_html_entities(html.substr(val_start, i - val_start));
                    if (i < n && html[i] == quote) ++i;
                } else {
                    std::size_t val_start = i;
                    while (i < n && !std::isspace(static_cast<unsigned char>(html[i])) && html[i] != '>') ++i;
                    value = decode_html_entities(html.substr(val_start, i - val_start));
                }
                tag.attributes.emplace_back(std::move(attr_name), std::move(value));
            } else {
                // Булев атрибут без '='
                tag.attributes.emplace_back(std::move(attr_name), std::nullopt);
            }
        }
        tags.push_back(std::move(tag));
    }

    return tags;
}

// ============================================================
// Разбор полей PEP 503
// ============================================================

std::optional<yv::VersionSpecifiers> parse_requires_python_attr(std::string_view raw) {
    std::string_view s = trim_sv(raw);
    if (s.empty()) return std::nullopt;
    try {
        return yv::VersionSpecifiers::parse(s);
    } catch (...) {
        return std::nullopt;
    }
}

bool insert_lenient_hash_kv(yv::pypi::Hashes& hashes, std::string_view part) {
    auto eq = part.find('=');
    if (eq == std::string_view::npos) return false;
    std::string algo = lower_ascii(trim_sv(part.substr(0, eq)));
    std::string_view val = trim_sv(part.substr(eq + 1));
    if (val.empty()) return false;
    for (char c : val) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    }
    std::string hex = lower_ascii(val);
    if (algo == "md5") { hashes.md5 = yv::SmallString(std::move(hex)); return true; }
    if (algo == "sha256") { hashes.sha256 = yv::SmallString(std::move(hex)); return true; }
    if (algo == "sha384") { hashes.sha384 = yv::SmallString(std::move(hex)); return true; }
    if (algo == "sha512") { hashes.sha512 = yv::SmallString(std::move(hex)); return true; }
    if (algo == "blake2b") { hashes.blake2b = yv::SmallString(std::move(hex)); return true; }
    return false;
}

yv::pypi::CoreMetadataField parse_core_metadata_attr(std::string_view raw) {
    std::string l = lower_ascii(trim_sv(raw));
    if (l.empty() || l == "true") {
        return yv::pypi::CoreMetadataField::from_bool(true);
    }
    if (l == "false") {
        return yv::pypi::CoreMetadataField::from_bool(false);
    }
    // Попытка распарсить хэш (формат "sha256=..." или comma-separated)
    yv::pypi::Hashes hashes;
    std::size_t start = 0;
    std::string_view r = trim_sv(raw);
    while (start <= r.size()) {
        auto comma = r.find(',', start);
        std::string_view part = (comma == std::string_view::npos)
                                    ? r.substr(start)
                                    : r.substr(start, comma - start);
        std::string_view trimmed = trim_sv(part);
        if (!trimmed.empty()) {
            try {
                auto parsed = yv::pypi::Hashes::parse_fragment(trimmed);
                for (const auto& [algo, digest] : parsed.items()) {
                    auto hd = yv::pypi::HashDigest::try_parse(std::string(algo) + "=" + std::string(digest));
                    if (std::holds_alternative<yv::pypi::HashDigest>(hd)) {
                        hashes.insert(std::get<yv::pypi::HashDigest>(hd));
                    }
                }
            } catch (...) {
                // Мягкий разбор нестандартных/укороченных хэшей из PEP 503 HTML-атрибутов
                insert_lenient_hash_kv(hashes, trimmed);
            }
        }
        if (comma == std::string_view::npos) break;
        start = comma + 1;
    }
    if (!hashes.is_empty()) {
        return yv::pypi::CoreMetadataField::from_hashes(std::move(hashes));
    }
    return yv::pypi::CoreMetadataField::from_bool(false);
}

std::optional<yv::pypi::Yanked> parse_yanked_attr(std::optional<std::string_view> raw) {
    if (!raw.has_value()) return std::nullopt;
    std::string_view s = trim_sv(*raw);
    if (s.empty()) {
        return yv::pypi::Yanked::from_bool(true);
    }
    return yv::pypi::Yanked::from_reason(yv::SmallString(std::string(s)));
}

// ============================================================
// SimpleDetailHTML
// ============================================================

SimpleDetailHTML SimpleDetailHTML::parse(std::string_view text, const yv::DisplaySafeUrl& url) {
    auto tags = parse_html_tags(text);

    SimpleDetailHTML detail;
    detail.base = yv::pypi::BaseUrl(url);

    // 1. Разбираем <meta> в <head>: статус проекта PEP 792 и <base href>
    bool in_head = false;
    std::optional<std::string> status_str;
    std::optional<std::string> status_reason;
    std::optional<std::string> base_href;

    for (const auto& tag : tags) {
        if (tag.name == "head") {
            in_head = true;
            continue;
        }
        if (tag.name == "a" || tag.name == "link") {
            // По спецификации HTML <base> должен идти до тегов с URL
            break;
        }
        if (tag.name == "meta" && in_head) {
            if (auto name = tag.attr_value("name"); name.has_value()) {
                if (*name == "pypi:project-status") {
                    status_str = std::string(tag.attr_value("content").value_or(""));
                } else if (*name == "pypi:project-status-reason") {
                    status_reason = std::string(tag.attr_value("content").value_or(""));
                }
            }
        }
        if (tag.name == "base" && !base_href.has_value()) {
            if (auto href = tag.attr_value("href"); href.has_value() && !href->empty()) {
                base_href = resolve_url(url.as_str(), *href);
            }
        }
    }

    if (base_href.has_value()) {
        try {
            detail.base = yv::pypi::BaseUrl(yv::DisplaySafeUrl::parse_relaxed(*base_href));
        } catch (...) {}
    }

    if (status_str.has_value()) {
        if (auto st = yv::pypi::project_status::status_from_str(*status_str)) {
            detail.project_status.status = *st;
            if (status_reason.has_value() && !status_reason->empty()) {
                detail.project_status.reason = yv::SmallString(*status_reason);
            }
        }
    }

    const std::string_view effective_base = detail.base.as_str();

    // 2. Разбираем все теги <a>
    for (const auto& tag : tags) {
        if (tag.name != "a") continue;
        auto href_opt = tag.attr_value("href");
        if (!href_opt.has_value() || href_opt->empty()) continue;

        std::string_view raw_href = trim_sv(*href_opt);
        auto [url_no_frag, fragment] = split_fragment(raw_href);

        std::string resolved = resolve_url(effective_base, url_no_frag);

        yv::pypi::SimpleMetadatum meta;
        meta.url = resolved;

        // Хэш из URL fragment (#sha256=... / #md5=...)
        if (!fragment.empty()) {
            try {
                if (auto parsed_frag = yv::pypi::Hashes::parse_url_fragment(fragment)) {
                    meta.hashes = std::move(*parsed_frag);
                }
            } catch (...) {
                // Мягкий разбор параметров фрагмента, если длина hex нестандартна
                std::size_t pos = 0;
                while (pos <= fragment.size()) {
                    auto amp = fragment.find('&', pos);
                    std::string_view part = (amp == std::string_view::npos)
                                                ? fragment.substr(pos)
                                                : fragment.substr(pos, amp - pos);
                    insert_lenient_hash_kv(meta.hashes, part);
                    if (amp == std::string_view::npos) break;
                    pos = amp + 1;
                }
            }
        }

        // Имя файла из URL
        if (auto fname = filename_from_url(resolved)) {
            meta.filename = std::move(*fname);
        } else {
            meta.filename = resolved;
        }

        // data-requires-python
        if (auto rp = tag.attr_value("data-requires-python"); rp.has_value() && !rp->empty()) {
            meta.requires_python_raw = std::string(*rp);
            meta.requires_python = parse_requires_python_attr(*rp);
        }

        // data-core-metadata (PEP 714) / data-dist-info-metadata (PEP 658)
        if (auto cm = tag.attr_value("data-core-metadata"); cm.has_value()) {
            meta.core_metadata = parse_core_metadata_attr(*cm);
            meta.dist_info_metadata = std::string(*cm);
        } else if (auto dim = tag.attr_value("data-dist-info-metadata"); dim.has_value()) {
            meta.dist_info_metadata = std::string(*dim);
            meta.core_metadata = parse_core_metadata_attr(*dim);
        }

        // data-yanked
        if (tag.has_attr("data-yanked")) {
            meta.yanked = parse_yanked_attr(tag.attr_value("data-yanked"));
        }

        // data_size (нестандартное, но встречается)
        if (auto sz = tag.attr_value("data-size"); sz.has_value() && !sz->empty()) {
            try {
                meta.size = std::stoull(std::string(*sz));
            } catch (...) {}
        }

        detail.files.push_back(std::move(meta));
    }

    // Сортировка файлов по имени (паритет с upstream SimpleDetailHTML::parse)
    std::sort(detail.files.begin(), detail.files.end(),
              [](const yv::pypi::SimpleMetadatum& a, const yv::pypi::SimpleMetadatum& b) {
                  return a.filename < b.filename;
              });

    return detail;
}

SimpleDetailHTML SimpleDetailHTML::parse(std::string_view text, std::string_view url) {
    yv::DisplaySafeUrl safe = yv::DisplaySafeUrl::parse_relaxed(url);
    return parse(text, safe);
}

std::optional<SimpleDetailHTML> parse_simple_html(std::string_view html,
                                                  std::string_view base_url) {
    try {
        return SimpleDetailHTML::parse(html, base_url);
    } catch (...) {
        return std::nullopt;
    }
}

// ============================================================
// SimpleDetailJson
// ============================================================

SimpleDetailJson SimpleDetailJson::parse(std::string_view json_str,
                                         const yv::DisplaySafeUrl& base_url) {
    SimpleDetailJson detail;
    detail.base = yv::pypi::BaseUrl(base_url);
    detail.simple = yv::pypi::SimpleJson::parse(json_str);
    return detail;
}

SimpleDetailJson SimpleDetailJson::parse(std::string_view json_str, std::string_view base_url) {
    yv::DisplaySafeUrl safe = yv::DisplaySafeUrl::parse_relaxed(base_url);
    return parse(json_str, safe);
}

std::optional<SimpleDetailJson> parse_simple_json(std::string_view json_str,
                                                  std::string_view base_url) {
    try {
        return SimpleDetailJson::parse(json_str, base_url);
    } catch (...) {
        return std::nullopt;
    }
}

// ============================================================
// Извлечение имени файла и URL .metadata sidecar
// ============================================================

std::optional<std::string> filename_from_url(std::string_view url) {
    auto [no_frag, _] = split_fragment(url);
    auto q = no_frag.find('?');
    if (q != std::string_view::npos) {
        no_frag = no_frag.substr(0, q);
    }
    while (!no_frag.empty() && no_frag.back() == '/') {
        no_frag.remove_suffix(1);
    }
    if (no_frag.empty()) return std::nullopt;
    auto slash = no_frag.rfind('/');
    std::string_view seg = (slash == std::string_view::npos) ? no_frag : no_frag.substr(slash + 1);
    if (seg.empty()) return std::nullopt;
    return std::string(seg);
}

std::string dist_info_metadata_url(std::string_view dist_url) {
    auto [no_frag, _] = split_fragment(dist_url);
    auto q = no_frag.find('?');
    std::string base(no_frag.substr(0, q == std::string_view::npos ? std::string_view::npos : q));
    return base + ".metadata";
}

std::optional<yv::pypi::Hashes> metadata_hashes_from_field(
    const std::optional<yv::pypi::CoreMetadataField>& field) {
    if (!field.has_value()) return std::nullopt;
    if (field->kind == yv::pypi::CoreMetadataField::Kind::Hashes && !field->hashes.is_empty()) {
        return field->hashes;
    }
    return std::nullopt;
}

// ============================================================
// parse_html_links
// ============================================================

std::vector<FlatLink> parse_html_links(std::string_view html, std::string_view base_url) {
    std::vector<FlatLink> links;
    auto tags = parse_html_tags(html);
    for (const auto& tag : tags) {
        if (tag.name != "a") continue;
        auto href = tag.attr_value("href");
        if (!href.has_value() || href->empty()) continue;
        std::string resolved = resolve_url(base_url, *href);
        std::string text;
        // Попробуем извлечь текст ссылки после '>'
        auto lt = html.find('<');
        // При необходимости текст заполняется вызывающим по имени файла
        links.push_back(FlatLink{std::move(resolved), std::move(text)});
    }
    return links;
}

} // namespace yv::client
