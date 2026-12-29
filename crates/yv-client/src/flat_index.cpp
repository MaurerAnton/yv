// yv-client/flat_index.cpp: реализация FlatIndex и FlatIndexClient
// (парсинг PEP 503 HTML / PEP 691 JSON, локальных каталогов и HTTP --find-links).

#include "yv/client/registry_client.hpp"
#include "yv/client/html.hpp"
#include "yv/distribution_filename.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace yv::client {

namespace fs = std::filesystem;

namespace {

std::string normalize_name_lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '_' || c == '.') out.push_back('-');
        else out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string resolve_relative_url(std::string_view base_url, std::string_view href) {
    if (href.starts_with("http://") || href.starts_with("https://") || href.starts_with("file://")) {
        return std::string(href);
    }
    if (base_url.empty()) return std::string(href);
    try {
        auto base = yv::DisplaySafeUrl::parse_relaxed(base_url);
        return base.join(href).to_raw_string();
    } catch (...) {
        return std::string(href);
    }
}

} // namespace

// ============================================================
// FlatIndex
// ============================================================

FlatIndex FlatIndex::parse(std::string_view html) {
    FlatIndex idx;
    auto tags = parse_html_tags(html);
    for (const auto& tag : tags) {
        if (tag.name != "a") continue;
        auto href_opt = tag.attr_value("href");
        if (!href_opt.has_value() || href_opt->empty()) continue;

        std::string_view href = *href_opt;
        std::string_view url_no_frag = href;
        std::string_view fragment;
        if (auto h = href.find('#'); h != std::string_view::npos) {
            url_no_frag = href.substr(0, h);
            fragment = href.substr(h + 1);
        }

        // Извлекаем имя пакета из последнего сегмента пути URL
        std::string_view path = url_no_frag;
        if (auto scheme = path.find("://"); scheme != std::string_view::npos) {
            auto slash = path.find('/', scheme + 3);
            path = (slash == std::string_view::npos) ? std::string_view{} : path.substr(slash + 1);
        }
        while (!path.empty() && path.back() == '/') path.remove_suffix(1);
        std::string name;
        if (!path.empty()) {
            auto slash = path.rfind('/');
            std::string_view seg = (slash == std::string_view::npos) ? path : path.substr(slash + 1);
            name = normalize_name_lower(seg);
        }
        if (name.empty()) continue;

        std::string full_url = std::string(url_no_frag);
        if (!fragment.empty()) {
            full_url += "#";
            full_url += fragment;
        }
        idx.packages_.emplace_back(std::move(name), std::move(full_url));
    }
    return idx;
}

std::vector<std::string> FlatIndex::find_package_urls(const std::string& package_name) const {
    std::string norm = normalize_name_lower(package_name);
    std::vector<std::string> urls;
    for (const auto& [name, url] : packages_) {
        if (name == norm) {
            urls.push_back(url);
        }
    }
    return urls;
}

void FlatIndex::add_entry(FlatIndexEntry entry) {
    // Заполняем filename из URL, если не задан
    if (entry.filename.empty()) {
        entry.filename = filename_from_url(entry.url).value_or(std::string{});
    }
    // Извлекаем хэш из fragment URL при наличии
    if (auto hash = entry.url.find('#'); hash != std::string::npos) {
        if (!entry.hashes.has_value()) {
            if (auto parsed = yv::pypi::Hashes::parse_url_fragment(entry.url.substr(hash + 1))) {
                entry.hashes = std::move(*parsed);
            }
        }
        // Храним URL без fragment
        entry.url.resize(hash);
    }
    entries_.push_back(std::move(entry));
}

void FlatIndex::extend(const FlatIndex& other) {
    packages_.insert(packages_.end(), other.packages_.begin(), other.packages_.end());
    entries_.insert(entries_.end(), other.entries_.begin(), other.entries_.end());
    offline_ = offline_ || other.offline_;
}

std::vector<const FlatIndexEntry*> FlatIndex::find_package_entries(const yv::PackageName& package_name) const {
    std::vector<const FlatIndexEntry*> out;
    for (const auto& entry : entries_) {
        if (entry.filename.empty()) continue;
        if (auto parsed = yv::filename::DistFilename::try_from_normalized_filename(entry.filename)) {
            if (parsed->name() == package_name) {
                out.push_back(&entry);
            }
        }
    }
    return out;
}

// ============================================================
// FlatIndexClient
// ============================================================

FlatIndexClient::FlatIndexClient(BaseClient& base_client, yv::cache::Cache& cache)
    : base_client_(base_client), cache_(cache) {}

FlatIndex FlatIndexClient::parse_page(std::string_view content,
                                      std::string_view base_url,
                                      bool is_json) {
    FlatIndex index;
    auto start = content.find_first_not_of(" \t\r\n");
    bool looks_json = is_json || (start != std::string_view::npos && content[start] == '{');

    if (looks_json) {
        try {
            auto parsed = yv::pypi::SimpleJson::parse(content);
            for (const auto& meta : parsed.files) {
                FlatIndexEntry entry;
                entry.filename = meta.filename.empty()
                                     ? filename_from_url(meta.url).value_or(std::string{})
                                     : meta.filename;
                entry.url = resolve_relative_url(base_url, meta.url);
                entry.size = meta.size.value_or(0);
                if (!meta.hashes.is_empty()) entry.hashes = meta.hashes;
                entry.requires_python = meta.requires_python;
                entry.yanked = meta.is_yanked();
                if (!base_url.empty()) entry.index = yv::dist::IndexUrl(std::string(base_url));
                index.add_entry(std::move(entry));
            }
            return index;
        } catch (...) {
            // Откатываемся к HTML
        }
    }

    auto detail = base_url.empty()
                      ? SimpleDetailHTML::parse(content, "https://pypi.org/simple/")
                      : SimpleDetailHTML::parse(content, base_url);
    for (const auto& meta : detail.files) {
        FlatIndexEntry entry;
        entry.filename = meta.filename.empty()
                             ? filename_from_url(meta.url).value_or(std::string{})
                             : meta.filename;
        entry.url = base_url.empty() ? meta.url : resolve_relative_url(base_url, meta.url);
        entry.size = meta.size.value_or(0);
        if (!meta.hashes.is_empty()) entry.hashes = meta.hashes;
        entry.requires_python = meta.requires_python;
        entry.yanked = meta.is_yanked();
        if (!base_url.empty()) entry.index = yv::dist::IndexUrl(std::string(base_url));
        index.add_entry(std::move(entry));
    }
    return index;
}

std::optional<FlatIndex> FlatIndexClient::fetch_directory(const fs::path& dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec) || ec) return std::nullopt;

    FlatIndex index;
    for (const auto& dir_entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!dir_entry.is_regular_file(ec) || ec) continue;
        std::string fname = dir_entry.path().filename().string();
        // Проверяем, является ли файл дистрибутивом (wheel или sdist)
        auto parsed = yv::filename::DistFilename::try_from_normalized_filename(fname);
        if (!parsed) continue;

        FlatIndexEntry entry;
        entry.filename = fname;
        std::string abs_path = dir_entry.path().string();
        entry.url = "file://" + abs_path;
        entry.size = dir_entry.file_size(ec);
        entry.index = yv::dist::IndexUrl::from_path(dir.string());
        index.add_entry(std::move(entry));
    }
    return index;
}

std::optional<FlatIndex> FlatIndexClient::fetch_local_file(const fs::path& path,
                                                           std::string_view base_url) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string effective_base = base_url.empty()
                                     ? ("file://" + path.parent_path().string() + "/")
                                     : std::string(base_url);
    return parse_page(content, effective_base);
}

FlatIndex FlatIndexClient::fetch(const yv::dist::IndexUrl& location) {
    const std::string& raw = location.url();

    // 1. Локальный путь через file:// или прямой путь ФС
    if (location.is_file() || raw.starts_with("file://")) {
        fs::path p;
        if (raw.starts_with("file://")) {
            std::string local = raw.substr(7);
            // Убираем возможный префикс localhost
            if (local.starts_with("localhost/")) local = local.substr(9);
            p = fs::path(local);
        } else {
            p = fs::path(raw);
        }
        std::error_code ec;
        if (fs::is_directory(p, ec) && !ec) {
            return fetch_directory(p).value_or(FlatIndex{});
        }
        if (fs::is_regular_file(p, ec) && !ec) {
            return fetch_local_file(p, raw).value_or(FlatIndex{});
        }
        return FlatIndex{};
    }

    // Проверяем, похож ли путь на локальную директорию
    std::error_code ec;
    if (fs::exists(fs::path(raw), ec) && !ec) {
        if (fs::is_directory(fs::path(raw), ec)) {
            return fetch_directory(fs::path(raw)).value_or(FlatIndex{});
        }
        return fetch_local_file(fs::path(raw), raw).value_or(FlatIndex{});
    }

    // 2. HTTP/HTTPS
    if (Connectivity::is_offline()) {
        FlatIndex empty;
        empty.mark_offline();
        return empty;
    }

    HttpRequest req;
    req.url = raw;
    req.method = "GET";
    req.headers["Accept"] = "application/vnd.pypi.simple.v1+json, text/html;q=0.5";
    try {
        auto resp = base_client_.execute(req);
        if (!resp.is_success()) {
            FlatIndex empty;
            empty.mark_offline();
            return empty;
        }
        std::string ct = resp.header("content-type").value_or("");
        bool is_json = ct.find("json") != std::string::npos;
        std::string base_url = resp.effective_url.empty() ? raw : resp.effective_url;
        return parse_page(resp.body, base_url, is_json);
    } catch (const HttpError&) {
        FlatIndex empty;
        empty.mark_offline();
        return empty;
    }
}

FlatIndex FlatIndexClient::fetch_all(const yv::dist::IndexLocations& index_locations) {
    FlatIndex combined;
    for (const auto& flat : index_locations.flat_indexes()) {
        combined.extend(fetch(flat));
    }
    return combined;
}

} // namespace yv::client
