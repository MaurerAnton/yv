// Реализация ParsedUrl / VerbatimParsedUrl

#include "yv/pypi_types/parsed_url.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace yv::pypi {

namespace {

std::string lower_ascii(std::string_view s) {
    std::string out(s.size(), '\0');
    for (std::size_t i = 0; i < s.size(); ++i) {
        out[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
    }
    return out;
}

// Разбор фрагмента URL параметров вида `subdirectory=src&editable=true&virtual=...`.
std::optional<std::string> parse_fragment_param(std::string_view fragment,
                                                std::string_view key) {
    std::size_t pos = 0;
    while (pos <= fragment.size()) {
        std::size_t amp = fragment.find('&', pos);
        std::string_view part = (amp == std::string_view::npos)
            ? fragment.substr(pos)
            : fragment.substr(pos, amp - pos);
        auto eq = part.find('=');
        if (eq != std::string_view::npos) {
            std::string_view k = part.substr(0, eq);
            std::string_view v = part.substr(eq + 1);
            if (k == key) {
                return std::string(v);
            }
        }
        if (amp == std::string_view::npos) break;
        pos = amp + 1;
    }
    return std::nullopt;
}

std::filesystem::path url_to_local_path(const DisplaySafeUrl& url) {
    std::string p = url.path();
    // Декодирование %20 и базовых percent-encoding для file:// URL.
    std::string decoded;
    decoded.reserve(p.size());
    for (std::size_t i = 0; i < p.size(); ++i) {
        if (p[i] == '%' && i + 2 < p.size() &&
            std::isxdigit(static_cast<unsigned char>(p[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(p[i + 2]))) {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
                return 10 + (c - 'a');
            };
            decoded.push_back(static_cast<char>((hex(p[i + 1]) << 4) | hex(p[i + 2])));
            i += 2;
        } else {
            decoded.push_back(p[i]);
        }
    }
    // Убираем завершающий слэш каталога, кроме корня `/`.
    while (decoded.size() > 1 && decoded.back() == '/') {
        decoded.pop_back();
    }
    return std::filesystem::path(decoded);
}

} // namespace

// ============================================================================
// ParsedUrl
// ============================================================================

bool ParsedUrl::is_editable() const {
    if (auto* dir = std::get_if<ParsedDirectoryUrl>(&value_)) {
        return dir->is_editable() || (dir->virtual_path.has_value() && !dir->virtual_path->empty());
    }
    return false;
}

void ParsedUrl::make_editable() {
    auto* dir = std::get_if<ParsedDirectoryUrl>(&value_);
    if (!dir) {
        if (is_git()) {
            throw MakeEditableError(MakeEditableError::Kind::Git,
                                    "Git sources cannot be editable");
        }
        if (is_archive()) {
            throw MakeEditableError(MakeEditableError::Kind::RemoteArchive,
                                    "Remote archives cannot be editable");
        }
        throw MakeEditableError(MakeEditableError::Kind::LocalArchive,
                                "Local archives cannot be editable");
    }
    if (dir->editable.value_or(false)) return;
    dir->editable = true;
    // Добавляем фрагмент `editable=true` к сохранённому URL.
    std::string u = std::string(dir->url.as_str());
    auto hash_pos = u.find('#');
    if (hash_pos == std::string::npos) {
        u += "#editable=true";
    } else {
        u += "&editable=true";
    }
    dir->url = DisplaySafeUrl::parse_relaxed(u);
}

const std::filesystem::path& ParsedUrl::install_path() const {
    if (auto* p = std::get_if<ParsedPathUrl>(&value_)) return p->install_path;
    if (auto* d = std::get_if<ParsedDirectoryUrl>(&value_)) return d->install_path;
    if (auto* g = std::get_if<ParsedGitUrl>(&value_)) return g->install_path;
    return std::get<ParsedArchiveUrl>(value_).install_path;
}

std::string ParsedUrl::url_string() const {
    if (auto* p = std::get_if<ParsedPathUrl>(&value_)) return std::string(p->url.as_str());
    if (auto* d = std::get_if<ParsedDirectoryUrl>(&value_)) return std::string(d->url.as_str());
    if (auto* g = std::get_if<ParsedGitUrl>(&value_)) return g->url.to_string();
    return std::string(std::get<ParsedArchiveUrl>(value_).url.as_str());
}

std::variant<ParsedUrl, ParsedUrlError> ParsedUrl::try_from(const DisplaySafeUrl& url) {
    std::string scheme = lower_ascii(url.scheme());

    // Git-схема (git+https, git+ssh, ...) или URL с fragment subdirectory.
    if (scheme.starts_with("git+") || scheme == "git") {
        auto git_res = yv::git::GitUrl::parse(url.as_str());
        if (std::holds_alternative<yv::git::GitUrlParseError>(git_res)) {
            return ParsedUrlError(
                ParsedUrlError::Kind::Url,
                std::string("Invalid Git URL: ") + std::get<yv::git::GitUrlParseError>(git_res).what(),
                std::string(url.as_str()));
        }
        ParsedGitUrl git_entry;
        git_entry.url = std::get<yv::git::GitUrl>(git_res);
        git_entry.install_path.clear();
        return ParsedUrl(std::move(git_entry));
    }

    // Локальный file:// URL.
    if (scheme == "file") {
        std::filesystem::path local = url_to_local_path(url);
        std::string local_str = local.string();
        std::error_code ec;
        bool is_dir = false;
        if (std::filesystem::exists(local, ec)) {
            is_dir = std::filesystem::is_directory(local, ec);
        } else {
            // При отсутствии файла на диске: путь без расширения считаем каталогом,
            // с расширением — файлом-архивом.
            is_dir = !local.has_extension();
        }

        if (is_dir) {
            ParsedDirectoryUrl dir_entry;
            dir_entry.url = url;
            dir_entry.install_path = local;
            if (auto frag = url.fragment()) {
                if (auto ed = parse_fragment_param(*frag, "editable")) {
                    dir_entry.editable = (*ed == "true" || *ed == "1");
                }
                if (auto virt = parse_fragment_param(*frag, "virtual")) {
                    dir_entry.virtual_path = *virt;
                }
                // Удаляем служебные параметры editable/virtual из install_path? В upstream
                // install_path остаётся физическим путём (без фрагмента), subdirectory не используется.
            }
            if (auto sub = url.fragment()) {
                if (auto subdir = parse_fragment_param(*sub, "subdirectory")) {
                    dir_entry.install_path /= *subdir;
                }
            }
            return ParsedUrl(std::move(dir_entry));
        }

        // Файл/архив.
        auto ext_res = yv::filename::DistExtension::from_path(std::string_view(local_str));
        if (std::holds_alternative<std::string>(ext_res)) {
            return ParsedUrlError(
                ParsedUrlError::Kind::MissingExtensionPath,
                "Expected path (`" + local_str + "`) to end in a supported file extension: " +
                    std::get<std::string>(ext_res),
                std::string(url.as_str()));
        }
        ParsedPathUrl path_entry;
        path_entry.url = url;
        path_entry.install_path = local;
        path_entry.ext = std::get<yv::filename::DistExtension>(ext_res);
        return ParsedUrl(std::move(path_entry));
    }

    // Удалённый архив (http/https и др.).
    ParsedArchiveUrl arch;
    arch.url = url;
    if (auto frag = url.fragment()) {
        if (auto sub = parse_fragment_param(*frag, "subdirectory")) {
            arch.subdirectory = std::filesystem::path(*sub);
        }
    }
    if (url.has_host()) {
        arch.install_path = std::filesystem::path(url.path());
        if (!arch.install_path.empty() && arch.install_path.is_absolute()) {
            arch.install_path = arch.install_path.relative_path();
        }
        if (arch.subdirectory) {
            arch.install_path /= *arch.subdirectory;
        }
    }
    return ParsedUrl(std::move(arch));
}

ParsedUrl ParsedUrl::parse(const DisplaySafeUrl& url) {
    auto res = try_from(url);
    if (std::holds_alternative<ParsedUrlError>(res)) {
        throw std::get<ParsedUrlError>(std::move(res));
    }
    return std::get<ParsedUrl>(std::move(res));
}

// ============================================================================
// VerbatimParsedUrl
// ============================================================================

std::variant<VerbatimParsedUrl, ParsedUrlError> VerbatimParsedUrl::try_parse(
    std::string_view url_str,
    const std::optional<std::filesystem::path>& working_dir) {
    std::string input(url_str);
    // Если это относительный локальный путь и задан working_dir — достраиваем file:// URL.
    if (working_dir && input.find("://") == std::string::npos &&
        !input.starts_with("git+") && !input.starts_with("file:")) {
        std::filesystem::path p(input);
        if (p.is_relative()) {
            p = *working_dir / p;
        }
        if (auto file_url = DisplaySafeUrl::from_file_path(p)) {
            DisplaySafeUrl url = *file_url;
            auto parsed_res = ParsedUrl::try_from(url);
            if (std::holds_alternative<ParsedUrlError>(parsed_res)) {
                return std::get<ParsedUrlError>(std::move(parsed_res));
            }
            return VerbatimParsedUrl(std::get<ParsedUrl>(std::move(parsed_res)),
                                     std::move(url), input);
        }
    }

    DisplaySafeUrl url;
    try {
        url = DisplaySafeUrl::parse(input);
    } catch (const std::exception& e) {
        return ParsedUrlError(ParsedUrlError::Kind::VerbatimUrl,
                              std::string("Invalid URL `") + input + "`: " + e.what(),
                              input);
    }
    auto parsed_res = ParsedUrl::try_from(url);
    if (std::holds_alternative<ParsedUrlError>(parsed_res)) {
        return std::get<ParsedUrlError>(std::move(parsed_res));
    }
    return VerbatimParsedUrl(std::get<ParsedUrl>(std::move(parsed_res)),
                             std::move(url), input);
}

VerbatimParsedUrl VerbatimParsedUrl::parse(
    std::string_view url_str,
    const std::optional<std::filesystem::path>& working_dir) {
    auto res = try_parse(url_str, working_dir);
    if (std::holds_alternative<ParsedUrlError>(res)) {
        throw std::get<ParsedUrlError>(std::move(res));
    }
    return std::get<VerbatimParsedUrl>(std::move(res));
}

} // namespace yv::pypi
