#include "yv/distribution_types/index.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace yv::dist {

namespace {

std::string encode_index_name(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (char ch : raw) {
        if (ch == '-' || ch == '_' || ch == '.') {
            out.push_back('-');
        } else if (ch >= 'A' && ch <= 'Z') {
            out.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
            out.push_back(ch);
        } else {
            out.push_back('-');
        }
    }
    // Свёртка повторяющихся дефисов и обрезка краёв (паритет с pep503 normalization).
    std::string collapsed;
    collapsed.reserve(out.size());
    bool prev_dash = false;
    for (char ch : out) {
        if (ch == '-') {
            if (!prev_dash && !collapsed.empty()) {
                collapsed.push_back('-');
            }
            prev_dash = true;
        } else {
            collapsed.push_back(ch);
            prev_dash = false;
        }
    }
    while (!collapsed.empty() && collapsed.back() == '-') {
        collapsed.pop_back();
    }
    return collapsed;
}

} // namespace

// ============================================================
// IndexUrl
// ============================================================

IndexUrl::IndexUrl(std::string url, Scheme scheme)
    : url_(std::move(url)), scheme_(scheme) {}

IndexUrl IndexUrl::pypi() {
    return IndexUrl("https://pypi.org/simple/", Scheme::Https);
}

IndexUrl IndexUrl::from_path(const std::string& path) {
    std::string raw;
    if (path.starts_with("file://")) {
        raw = path;
    } else {
        std::filesystem::path fp(path);
        raw = "file://" + fp.lexically_normal().string();
    }
    return IndexUrl(std::move(raw), Scheme::File);
}

IndexUrl IndexUrl::parse(std::string_view s) {
    std::string raw(s);
    // Обработка URL вида `pypi` / `pypi-json` для обратной совместимости с uv.
    if (raw == "pypi") {
        return IndexUrl("https://pypi.org/simple/", Scheme::Https);
    }
    if (raw == "pypi-json") {
        return IndexUrl("https://pypi.org/pypi/", Scheme::Https);
    }
    if (raw.starts_with("https://")) {
        return IndexUrl(std::move(raw), Scheme::Https);
    }
    if (raw.starts_with("http://")) {
        return IndexUrl(std::move(raw), Scheme::Http);
    }
    if (raw.starts_with("file://")) {
        return IndexUrl(std::move(raw), Scheme::File);
    }
    // Если передан локальный путь без схемы — трактуем как file://.
    if (!raw.empty() && (raw[0] == '/' || raw[0] == '.')) {
        return from_path(raw);
    }
    return IndexUrl(std::move(raw), Scheme::Https);
}

bool IndexUrl::is_default_pypi() const {
    return url_ == "https://pypi.org/simple/" || url_ == "https://pypi.org/simple";
}

yv::DisplaySafeUrl IndexUrl::display_safe_url() const {
    auto parsed = yv::DisplaySafeUrl::parse_relaxed(url_);
    return parsed;
}

std::string IndexUrl::canonical_string() const {
    std::string s = url_;
    while (s.size() > 1 && s.back() == '/') {
        s.pop_back();
    }
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

IndexUrl IndexUrl::normalized() const {
    if (url_.empty() || is_file()) {
        return *this;
    }
    if (url_.back() != '/') {
        return IndexUrl(url_ + "/", scheme_);
    }
    return *this;
}

// ============================================================
// IndexName
// ============================================================

IndexName::IndexName(std::string name)
    : name_(encode_index_name(name)) {}

IndexName::IndexName(std::string_view name)
    : name_(encode_index_name(name)) {}

// ============================================================
// IndexLocations
// ============================================================

IndexLocations IndexLocations::from_defaults() {
    IndexLocations locs;
    locs.default_index_ = Index(IndexUrl::pypi(), false, true, true);
    return locs;
}

std::vector<Index> IndexLocations::indexes() const {
    if (no_index_) {
        return {};
    }
    std::vector<Index> result;
    if (default_index_.has_value()) {
        result.push_back(*default_index_);
    }
    for (const auto& idx : extra_indexes_) {
        result.push_back(idx);
    }
    return result;
}

std::vector<IndexUrl> IndexLocations::index_urls() const {
    auto all = indexes();
    std::vector<IndexUrl> urls;
    urls.reserve(all.size());
    for (const auto& idx : all) {
        urls.push_back(idx.url());
    }
    return urls;
}

bool IndexLocations::allows_index(const IndexUrl& url) const {
    if (no_index_) {
        return false;
    }
    auto canon = url.canonical_string();
    for (const auto& idx : indexes()) {
        if (idx.url().canonical_string() == canon) {
            return true;
        }
    }
    return false;
}

bool IndexLocations::should_generate_hashes() const noexcept {
    return !no_index_;
}

std::optional<std::pair<std::string, IndexUrl>> IndexLocations::index_by_name(
    const IndexName& name) const {
    for (const auto& idx : indexes()) {
        if (idx.name().has_value() && *idx.name() == name) {
            return std::make_pair(idx.name()->to_string(), idx.url());
        }
    }
    return std::nullopt;
}

} // namespace yv::dist
