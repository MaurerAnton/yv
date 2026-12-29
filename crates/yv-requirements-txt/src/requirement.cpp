// Реализация RequirementsTxtRequirement и RequirementEntry (порт uv-requirements-txt/src/requirement.rs).

#include "yv/requirements_txt.hpp"
#include "yv/git_types.hpp"
#include "yv/fs.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace yv::requirements_txt {

namespace {

std::string trim_ws(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return std::string(s);
}

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

// Извлечь `#subdirectory=...` или `&subdirectory=...` из фрагмента URL.
std::optional<std::string> extract_subdirectory(std::string_view url) {
    auto hash = url.find('#');
    if (hash == std::string_view::npos) {
        return std::nullopt;
    }
    auto frag = url.substr(hash + 1);
    for (std::string_view piece : {std::string_view("subdirectory="), std::string_view("&subdirectory=")}) {
        auto pos = frag.find(piece);
        if (pos != std::string_view::npos) {
            auto start = pos + piece.size();
            auto end = frag.find('&', start);
            auto sub = frag.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
            if (!sub.empty()) {
                return std::string(sub);
            }
        }
    }
    return std::nullopt;
}

// Извлечь `#egg=name` из VCS URL.
std::optional<std::string> extract_egg_name(std::string_view url) {
    auto hash = url.find('#');
    if (hash == std::string_view::npos) {
        return std::nullopt;
    }
    auto frag = url.substr(hash + 1);
    for (std::string_view piece : {std::string_view("egg="), std::string_view("&egg=")}) {
        auto pos = frag.find(piece);
        if (pos != std::string_view::npos) {
            auto start = pos + piece.size();
            auto end = frag.find('&', start);
            auto egg = frag.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
            // Отбрасываем опциональные extras: `pkg[extra]`
            auto bracket = egg.find('[');
            if (bracket != std::string_view::npos) {
                egg = egg.substr(0, bracket);
            }
            if (!egg.empty()) {
                return std::string(egg);
            }
        }
    }
    return std::nullopt;
}

// Разделить строку по первой `;` вне кавычек, чтобы отделить маркер PEP 508.
std::pair<std::string, std::optional<std::string>> split_semicolon_marker(std::string_view input) {
    bool in_single = false;
    bool in_double = false;
    for (std::size_t i = 0; i < input.size(); ++i) {
        char ch = input[i];
        if (ch == '\'' && !in_double) {
            in_single = !in_single;
        } else if (ch == '"' && !in_single) {
            in_double = !in_double;
        } else if (ch == ';' && !in_single && !in_double) {
            std::string left = trim_ws(input.substr(0, i));
            std::string right = trim_ws(input.substr(i + 1));
            return {left, right.empty() ? std::nullopt : std::optional<std::string>(right)};
        }
    }
    return {trim_ws(input), std::nullopt};
}

// Разобрать строку `name @ url` (PEP 508 direct URL).
std::optional<std::pair<std::string, std::string>> parse_at_url_spec(std::string_view left) {
    // Ищем ` @ ` или `@` после имени/extras; не путать с `user@host` в URL.
    auto at = left.find('@');
    if (at == std::string_view::npos || at == 0) {
        return std::nullopt;
    }
    auto prefix = trim_ws(left.substr(0, at));
    auto suffix = trim_ws(left.substr(at + 1));
    if (prefix.empty() || suffix.empty()) {
        return std::nullopt;
    }
    // Префикс должен быть именем пакета (возможно с `[extras]`), а не URL/путём с `://` или `/`.
    if (!std::isalnum(static_cast<unsigned char>(prefix.front())) ||
        prefix.find("://") != std::string::npos ||
        prefix.find('/') != std::string::npos ||
        prefix.find('\\') != std::string::npos) {
        return std::nullopt;
    }
    return std::make_pair(prefix, suffix);
}

// Извлечь имя пакета из URL или пути.
std::string infer_name_from_url_or_path(std::string_view raw,
                                        const std::filesystem::path& working_dir) {
    // Сначала проверяем `#egg=` (характерно для VCS-ссылок).
    if (auto egg = extract_egg_name(raw)) {
        return yv::PackageName::normalize(*egg);
    }
    // Убираем фрагмент и строку запроса.
    auto no_frag = raw.substr(0, raw.find('#'));
    auto no_query = no_frag.substr(0, no_frag.find('?'));
    // Убираем VCS/архивный суффикс `.git` и `@ref`.
    auto at_ref = no_query.find('@');
    // Для `git+https://...` нужно искать `@` после схемы/хоста, а не в `user@host`.
    std::string_view base = no_query;
    if (at_ref != std::string_view::npos) {
        auto scheme_end = base.find("://");
        if (scheme_end == std::string_view::npos || at_ref > scheme_end + 3) {
            // Если `@` находится после последнего `/`, это ревизия VCS.
            auto last_slash = base.rfind('/');
            if (last_slash != std::string_view::npos && at_ref > last_slash) {
                base = base.substr(0, at_ref);
            }
        }
    }
    // Убираем хвостовые слэши.
    while (base.size() > 1 && base.back() == '/') {
        base.remove_suffix(1);
    }
    // Берём последний сегмент пути.
    std::string_view seg = base;
    auto slash = seg.find_last_of("/\\");
    if (slash != std::string_view::npos) {
        seg = seg.substr(slash + 1);
    }
    std::string s(seg);
    // Убираем расширение `.git`, `.whl`, `.tar.gz`, `.zip`, `.tgz`.
    auto strip_ext = [](std::string& x, std::string_view ext) {
        if (x.size() > ext.size()) {
            std::string tail = to_lower_ascii(x.substr(x.size() - ext.size()));
            if (tail == ext) {
                x.resize(x.size() - ext.size());
            }
        }
    };
    strip_ext(s, ".tar.gz");
    strip_ext(s, ".tar.bz2");
    strip_ext(s, ".tar.xz");
    strip_ext(s, ".whl");
    strip_ext(s, ".zip");
    strip_ext(s, ".tgz");
    strip_ext(s, ".git");
    // Для wheel-файла `pkg-1.0-py3-none-any` отрезаем версию после первого `-` или `_` + цифры.
    auto dash = s.find('-');
    if (dash != std::string::npos && dash > 0) {
        s = s.substr(0, dash);
    }
    if (s.empty() && !working_dir.empty()) {
        return yv::PackageName::normalize(working_dir.filename().string());
    }
    return s.empty() ? std::string("unknown") : yv::PackageName::normalize(s);
}

} // namespace

// ============================================================
// MakeEditableError
// ============================================================

MakeEditableError::MakeEditableError(Kind k, std::string msg)
    : std::runtime_error(std::move(msg)), kind(k) {}

Hints MakeEditableError::hints() const {
    return Hints("Editable requirements must refer to a local directory");
}

// ============================================================
// RequirementOrigin
// ============================================================

std::string RequirementOrigin::to_string() const {
    std::ostringstream oss;
    if (!file.empty()) {
        oss << file.string();
        if (line > 0) {
            oss << ":" << line;
            if (column > 1) {
                oss << ":" << column;
            }
        }
    } else if (line > 0) {
        oss << "line " << line;
    }
    return oss.str();
}

// ============================================================
// RequirementsTxtRequirement
// ============================================================

RequirementsTxtRequirement RequirementsTxtRequirement::named(
    yv::Requirement req,
    std::optional<yv::VerbatimUrl> url,
    std::optional<std::string> subdirectory,
    std::optional<RequirementOrigin> origin) {
    RequirementsTxtRequirement out;
    out.kind_ = Kind::Named;
    out.requirement_ = std::move(req);
    out.url_ = std::move(url);
    out.subdirectory_ = std::move(subdirectory);
    out.origin_ = std::move(origin);
    out.raw_ = out.requirement_.to_string();
    return out;
}

RequirementsTxtRequirement RequirementsTxtRequirement::unnamed(
    std::string url,
    std::optional<std::string> subdirectory,
    std::optional<RequirementOrigin> origin) {
    RequirementsTxtRequirement out;
    out.kind_ = Kind::Unnamed;
    out.url_ = yv::VerbatimUrl{url, url};
    out.subdirectory_ = std::move(subdirectory);
    out.origin_ = std::move(origin);
    out.raw_ = std::move(url);
    return out;
}

const yv::Requirement& RequirementsTxtRequirement::requirement() const {
    if (kind_ != Kind::Named) {
        throw std::logic_error("RequirementsTxtRequirement is unnamed");
    }
    return requirement_;
}

std::optional<yv::VerbatimUrl> RequirementsTxtRequirement::direct_url() const {
    return url_;
}

std::optional<std::string> RequirementsTxtRequirement::subdirectory() const {
    return subdirectory_;
}

RequirementsTxtRequirement RequirementsTxtRequirement::with_origin(
    RequirementOrigin origin) const {
    RequirementsTxtRequirement copy = *this;
    copy.origin_ = std::move(origin);
    return copy;
}

void RequirementsTxtRequirement::make_editable() {
    if (!url_.has_value()) {
        throw MakeEditableError(MakeEditableError::Kind::Registry,
                                "Registry requirements cannot be editable");
    }
    editable_ = true;
}

std::string RequirementsTxtRequirement::name() const {
    if (kind_ == Kind::Named && !requirement_.name.empty()) {
        return requirement_.name;
    }
    if (url_.has_value()) {
        return infer_name_from_url_or_path(url_->as_str(), {});
    }
    return {};
}

std::string RequirementsTxtRequirement::to_string() const {
    if (kind_ == Kind::Named) {
        std::string s = requirement_.to_string();
        if (url_.has_value()) {
            // Вставляем ` @ <url>` после имени и extras, перед маркером `;`.
            auto semi = s.find(';');
            std::string main_part = semi == std::string::npos ? s : s.substr(0, semi);
            std::string marker_part = semi == std::string::npos ? std::string() : s.substr(semi);
            while (!main_part.empty() && std::isspace(static_cast<unsigned char>(main_part.back()))) {
                main_part.pop_back();
            }
            std::string out = main_part + " @ " + url_->as_str();
            if (subdirectory_.has_value()) {
                out += "#subdirectory=" + *subdirectory_;
            }
            if (!marker_part.empty()) {
                out += " " + marker_part;
            }
            return out;
        }
        return s;
    }
    return url_.has_value() ? url_->as_str() : raw_;
}

RequirementsTxtRequirement RequirementsTxtRequirement::parse(std::string_view input,
                                                            const std::filesystem::path& working_dir,
                                                            bool editable) {
    std::string trimmed = trim_ws(input);
    if (trimmed.empty()) {
        throw std::invalid_argument("Empty requirement string");
    }
    auto [main_part, marker_str] = split_semicolon_marker(trimmed);

    yv::MarkerTree marker = yv::MarkerTree::always_true();
    if (marker_str.has_value()) {
        marker = yv::MarkerTree::parse(*marker_str);
    }

    // Случай 1: именованное требование с прямой ссылкой `pkg @ url`.
    if (auto at_spec = parse_at_url_spec(main_part)) {
        auto req = yv::Requirement::parse(at_spec->first);
        req.marker = marker;
        std::string url_str = at_spec->second;
        auto subdir = extract_subdirectory(url_str);
        RequirementsTxtRequirement out;
        out.kind_ = Kind::Named;
        out.requirement_ = std::move(req);
        out.url_ = yv::VerbatimUrl{url_str, url_str};
        out.subdirectory_ = std::move(subdir);
        out.editable_ = editable;
        out.raw_ = trimmed;
        return out;
    }

    // Случай 2: прямой URL, VCS URL или локальный путь.
    if (is_direct_url_or_path(main_part)) {
        auto subdir = extract_subdirectory(main_part);
        std::string pkg_name = infer_name_from_url_or_path(main_part, working_dir);
        yv::Requirement req;
        req.name = pkg_name;
        req.marker = marker;
        RequirementsTxtRequirement out;
        out.kind_ = Kind::Unnamed;
        out.requirement_ = std::move(req);
        out.url_ = yv::VerbatimUrl{main_part, main_part};
        out.subdirectory_ = std::move(subdir);
        out.editable_ = editable;
        out.raw_ = trimmed;
        return out;
    }

    // Случай 3: стандартное именованное PEP 508 требование.
    yv::Requirement req = yv::Requirement::parse(main_part);
    req.marker = marker;

    // Особый случай `-e dagster`: если editable и нет версии/URL, трактуем как локальный путь.
    if (editable && !req.version_spec.has_value()) {
        std::filesystem::path p(main_part);
        if (!p.is_absolute() && !working_dir.empty()) {
            p = working_dir / p;
        }
        RequirementsTxtRequirement out;
        out.kind_ = Kind::Unnamed;
        out.requirement_ = std::move(req);
        std::string p_str = p.lexically_normal().string();
        out.url_ = yv::VerbatimUrl{p_str, p_str};
        out.editable_ = true;
        out.raw_ = trimmed;
        return out;
    }

    RequirementsTxtRequirement out;
    out.kind_ = Kind::Named;
    out.requirement_ = std::move(req);
    out.editable_ = editable;
    out.raw_ = trimmed;
    return out;
}

// ============================================================
// RequirementEntry
// ============================================================

yv::dist::Requirement RequirementEntry::to_dist_requirement() const {
    yv::Requirement req;
    if (requirement.is_named()) {
        req = requirement.requirement();
    } else {
        req.name = requirement.name();
        if (auto u = requirement.direct_url()) {
            req.url = u->as_str();
        }
    }
    auto url = requirement.direct_url();
    yv::dist::RequirementSource source;

    if (!url.has_value()) {
        source = yv::dist::RequirementSource::registry();
    } else {
        std::string u = url->as_str();
        if (is_vcs_url(u)) {
            // Нормализуем `git+...` перед разбором в yv::git::GitUrl.
            std::string git_input = u;
            if (git_input.starts_with("git+")) {
                git_input = git_input.substr(4);
            }
            auto parsed = yv::git::GitUrl::parse(git_input);
            if (std::holds_alternative<yv::git::GitUrl>(parsed)) {
                source = yv::dist::RequirementSource::git(
                    std::get<yv::git::GitUrl>(parsed),
                    requirement.subdirectory());
            } else {
                source = yv::dist::RequirementSource::url(u, requirement.subdirectory());
            }
        } else if (u.starts_with("http://") || u.starts_with("https://") || u.starts_with("file://")) {
            source = yv::dist::RequirementSource::url(u, requirement.subdirectory());
        } else {
            std::filesystem::path p(u);
            if (!p.is_absolute() && origin.has_value() && !origin->file.empty()) {
                p = origin->file.parent_path() / p;
            }
            bool is_dir = std::filesystem::is_directory(p);
            if (is_dir) {
                source = yv::dist::RequirementSource::directory(
                    p, editable, requirement.subdirectory());
            } else {
                source = yv::dist::RequirementSource::path(p, requirement.subdirectory());
            }
        }
    }

    yv::dist::Requirement dist_req(req, std::move(source), requirement.raw_string());
    return dist_req;
}

} // namespace yv::requirements_txt
