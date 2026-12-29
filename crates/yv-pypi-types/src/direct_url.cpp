// Реализация PEP 610 DirectUrl, Scheme, ModuleName, BaseUrl, EntryPoint

#include "yv/pypi_types/direct_url.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <sstream>

namespace yv::pypi {

namespace {

std::string trim_str(std::string_view s) {
    std::size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    std::size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return std::string(s.substr(b, e - b));
}

bool is_valid_identifier(std::string_view comp) {
    if (comp.empty()) return false;
    // Проверка идентификатора Python: ASCII или Unicode буквы/цифры/подчёркивание,
    // первая позиция — буква или подчёркивание (упрощённо UTF-8 >= 0x80 считаем буквой).
    auto is_alpha_or_high = [](unsigned char c) {
        return std::isalpha(c) != 0 || c == '_' || c >= 0x80;
    };
    auto is_alnum_or_high = [](unsigned char c) {
        return std::isalnum(c) != 0 || c == '_' || c >= 0x80;
    };
    if (!is_alpha_or_high(static_cast<unsigned char>(comp[0]))) return false;
    for (std::size_t i = 1; i < comp.size(); ++i) {
        if (!is_alnum_or_high(static_cast<unsigned char>(comp[i]))) return false;
    }
    return true;
}

std::string strip_vcs_prefix(std::string_view url_str) {
    // Удаляем префикс вида `git+` перед схемой для сериализации PEP 610.
    auto plus = url_str.find('+');
    auto colon = url_str.find(':');
    if (plus != std::string_view::npos && (colon == std::string_view::npos || plus < colon)) {
        return std::string(url_str.substr(plus + 1));
    }
    return std::string(url_str);
}

} // namespace

// ============================================================================
// Scheme
// ============================================================================

Scheme Scheme::from_json(const nlohmann::json& j) {
    if (!j.is_object()) {
        throw DirectUrlError(DirectUrlError::Kind::InvalidFormat, "Expected JSON object for Scheme");
    }
    Scheme s;
    auto read_path = [&](const char* key, std::filesystem::path& dst) {
        if (auto it = j.find(key); it != j.end() && it->is_string()) {
            dst = std::filesystem::path(it->get<std::string>());
        }
    };
    read_path("purelib", s.purelib);
    read_path("platlib", s.platlib);
    read_path("scripts", s.scripts);
    read_path("data", s.data);
    read_path("include", s.include);
    read_path("headers", s.headers);
    if (s.headers.empty()) s.headers = s.include;
    if (s.include.empty()) s.include = s.headers;
    return s;
}

nlohmann::json Scheme::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    j["purelib"] = purelib.string();
    j["platlib"] = platlib.string();
    j["scripts"] = scripts.string();
    j["data"] = data.string();
    j["include"] = include.string();
    j["headers"] = headers.empty() ? include.string() : headers.string();
    return j;
}

// ============================================================================
// ModuleName
// ============================================================================

std::variant<ModuleName, ModuleNameParseError> ModuleName::try_parse(std::string_view s) {
    if (s.empty()) {
        return ModuleNameParseError(ModuleNameParseError::Kind::Empty,
                                    "A module name must not be empty");
    }
    std::size_t pos = 0;
    while (pos <= s.size()) {
        std::size_t dot = s.find('.', pos);
        std::string_view comp = (dot == std::string_view::npos)
            ? s.substr(pos) : s.substr(pos, dot - pos);
        if (!is_valid_identifier(comp)) {
            return ModuleNameParseError(
                ModuleNameParseError::Kind::InvalidComponent,
                "Invalid module name component `" + std::string(comp) + "` in `" + std::string(s) + "`",
                std::string(comp),
                std::string(s));
        }
        if (dot == std::string_view::npos) break;
        pos = dot + 1;
    }
    return ModuleName(std::string(s));
}

ModuleName ModuleName::parse(std::string_view s) {
    auto res = try_parse(s);
    if (std::holds_alternative<ModuleNameParseError>(res)) {
        throw std::get<ModuleNameParseError>(std::move(res));
    }
    return std::get<ModuleName>(std::move(res));
}

std::variant<ModuleName, ModuleNameParseError> ModuleName::from_components(
    const std::vector<std::string_view>& components) {
    if (components.empty()) {
        return ModuleNameParseError(ModuleNameParseError::Kind::Empty,
                                    "A module name must not be empty");
    }
    std::string joined;
    for (std::size_t i = 0; i < components.size(); ++i) {
        if (i > 0) joined.push_back('.');
        joined += components[i];
    }
    for (std::string_view comp : components) {
        if (!is_valid_identifier(comp)) {
            return ModuleNameParseError(
                ModuleNameParseError::Kind::InvalidComponent,
                "Invalid module name component `" + std::string(comp) + "` in `" + joined + "`",
                std::string(comp), joined);
        }
    }
    return ModuleName(std::move(joined));
}

std::vector<ModuleName> ModuleName::prefixes() const {
    std::vector<ModuleName> out;
    if (value_.empty()) return out;
    std::size_t pos = 0;
    while ((pos = value_.find('.', pos)) != std::string::npos) {
        out.emplace_back(ModuleName(value_.substr(0, pos)));
        ++pos;
    }
    out.emplace_back(ModuleName(value_));
    return out;
}

// ============================================================================
// BaseUrl
// ============================================================================

std::variant<BaseUrl, std::string> BaseUrl::try_parse(std::string_view s) {
    try {
        return BaseUrl(DisplaySafeUrl::parse(s));
    } catch (const std::exception& e) {
        return std::string(e.what());
    }
}

BaseUrl BaseUrl::parse(std::string_view s) {
    return BaseUrl(DisplaySafeUrl::parse(s));
}

BaseUrl BaseUrl::from_json(const nlohmann::json& j) {
    if (!j.is_string()) {
        throw DirectUrlError(DirectUrlError::Kind::InvalidFormat, "Expected string for BaseUrl");
    }
    return BaseUrl::parse(j.get<std::string>());
}

nlohmann::json BaseUrl::to_json() const {
    return nlohmann::json(std::string(as_str()));
}

// ============================================================================
// EntryPoint
// ============================================================================

bool EntryPoint::is_valid_script_name(std::string_view name) {
    if (name.empty()) return false;
    bool has_non_dot = false;
    for (unsigned char c : name) {
        if (c != '.') {
            has_non_dot = true;
            if (c < 0x80 && !(std::isalnum(c) || c == '_' || c == '.' || c == '-')) {
                return false;
            }
        }
    }
    return has_non_dot;
}

std::vector<EntryPoint> EntryPoint::parse_entry_points_txt(std::string_view content) {
    std::vector<EntryPoint> out;
    std::string current_group;
    std::size_t pos = 0;
    while (pos < content.size()) {
        std::size_t nl = content.find('\n', pos);
        std::string_view raw = (nl == std::string_view::npos)
            ? content.substr(pos) : content.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? content.size() : nl + 1;
        if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);
        std::string line = trim_str(raw);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;

        if (line.front() == '[' && line.back() == ']') {
            current_group = line.substr(1, line.size() - 2);
            continue;
        }
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string name = trim_str(std::string_view(line).substr(0, eq));
        std::string value = trim_str(std::string_view(line).substr(eq + 1));
        if (!name.empty() && !current_group.empty()) {
            out.push_back(EntryPoint{std::move(name), std::move(value), current_group});
        }
    }
    return out;
}

std::string EntryPoint::format_entry_points_txt(const std::vector<EntryPoint>& entry_points) {
    // Группируем по group в порядке первого появления.
    std::vector<std::string> group_order;
    for (const auto& ep : entry_points) {
        if (std::find(group_order.begin(), group_order.end(), ep.group) == group_order.end()) {
            group_order.push_back(ep.group);
        }
    }
    std::string out;
    for (std::size_t gi = 0; gi < group_order.size(); ++gi) {
        if (gi > 0) out += "\n";
        out += "[" + group_order[gi] + "]\n";
        for (const auto& ep : entry_points) {
            if (ep.group == group_order[gi]) {
                out += ep.name + " = " + ep.value + "\n";
            }
        }
    }
    return out;
}

// ============================================================================
// VcsKind / DirInfo / ArchiveInfo / VcsInfo
// ============================================================================

std::string_view to_string(VcsKind vcs) {
    switch (vcs) {
    case VcsKind::Git: return "git";
    }
    return "git";
}

std::optional<VcsKind> vcs_kind_from_str(std::string_view s) {
    if (s == "git") return VcsKind::Git;
    return std::nullopt;
}

DirInfo DirInfo::from_json(const nlohmann::json& j) {
    DirInfo info;
    if (!j.is_object()) return info;
    if (auto it = j.find("editable"); it != j.end() && it->is_boolean()) {
        info.editable = it->get<bool>();
    }
    if (auto it = j.find("virtual"); it != j.end() && it->is_string()) {
        info.virtual_path = it->get<std::string>();
    }
    return info;
}

nlohmann::json DirInfo::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    if (editable) j["editable"] = true;
    if (virtual_path) j["virtual"] = *virtual_path;
    return j;
}

ArchiveInfo ArchiveInfo::from_json(const nlohmann::json& j) {
    ArchiveInfo info;
    if (!j.is_object()) return info;
    if (auto it = j.find("hash"); it != j.end() && it->is_string()) {
        info.hash = it->get<std::string>();
    }
    if (auto it = j.find("hashes"); it != j.end() && !it->is_null()) {
        try {
            info.hashes = Hashes::from_json(*it);
        } catch (const std::exception&) {
            // Игнорируем неподдерживаемые/битые хеши других инструментов.
        }
    }
    return info;
}

nlohmann::json ArchiveInfo::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    if (hash) {
        j["hash"] = *hash;
    } else if (hashes && !hashes->is_empty()) {
        // Если задан только hashes, выставляем hash предпочтительным алгоритмом.
        for (HashAlgorithm algo : preferred_hash_algorithms()) {
            if (auto val = hashes->get(to_string(algo))) {
                j["hash"] = std::string(to_string(algo)) + "=" + std::string(*val);
                break;
            }
        }
    }
    if (hashes && !hashes->is_empty()) {
        j["hashes"] = hashes->to_json();
    }
    return j;
}

VcsInfo VcsInfo::from_json(const nlohmann::json& j) {
    VcsInfo info;
    if (!j.is_object()) return info;
    if (auto it = j.find("vcs"); it != j.end() && it->is_string()) {
        auto parsed = vcs_kind_from_str(it->get<std::string>());
        if (!parsed) {
            throw DirectUrlError(DirectUrlError::Kind::UnsupportedVcs,
                                 "Unsupported VCS: " + it->get<std::string>());
        }
        info.vcs = *parsed;
    }
    if (auto it = j.find("commit_id"); it != j.end() && it->is_string()) {
        info.commit_id = it->get<std::string>();
    }
    if (auto it = j.find("requested_revision"); it != j.end() && it->is_string()) {
        info.requested_revision = it->get<std::string>();
    }
    if (auto it = j.find("git_lfs"); it != j.end() && it->is_boolean()) {
        info.git_lfs = it->get<bool>();
    }
    return info;
}

nlohmann::json VcsInfo::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    j["vcs"] = std::string(to_string(vcs));
    if (commit_id) j["commit_id"] = *commit_id;
    if (requested_revision) j["requested_revision"] = *requested_revision;
    if (git_lfs) j["git_lfs"] = *git_lfs;
    return j;
}

// ============================================================================
// DirectUrl
// ============================================================================

DirectUrl DirectUrl::local_directory(DisplaySafeUrl url,
                                     bool editable,
                                     std::optional<std::string> virtual_path,
                                     std::optional<std::filesystem::path> subdirectory) {
    DirectUrl d;
    d.kind = Kind::LocalDirectory;
    d.url = std::move(url);
    d.dir_info.editable = editable;
    d.dir_info.virtual_path = std::move(virtual_path);
    d.subdirectory = std::move(subdirectory);
    return d;
}

DirectUrl DirectUrl::archive_url(DisplaySafeUrl url,
                                 ArchiveInfo archive_info,
                                 std::optional<std::filesystem::path> subdirectory) {
    DirectUrl d;
    d.kind = Kind::ArchiveUrl;
    d.url = std::move(url);
    d.archive_info = std::move(archive_info);
    d.subdirectory = std::move(subdirectory);
    return d;
}

DirectUrl DirectUrl::vcs_url(DisplaySafeUrl url,
                             VcsInfo vcs_info,
                             std::optional<std::filesystem::path> subdirectory,
                             std::optional<std::filesystem::path> path) {
    DirectUrl d;
    d.kind = Kind::VcsUrl;
    d.url = std::move(url);
    d.vcs_info = std::move(vcs_info);
    d.subdirectory = std::move(subdirectory);
    d.path = std::move(path);
    return d;
}

DirectUrl DirectUrl::from_git_url(const yv::git::GitUrl& git_url,
                                  std::optional<std::filesystem::path> subdirectory) {
    DirectUrl d;
    d.kind = Kind::VcsUrl;
    std::string prefixed = "git+" + std::string(git_url.url().as_str());
    try {
        d.url = DisplaySafeUrl::parse_relaxed(prefixed);
    } catch (const std::exception&) {
        d.url = DisplaySafeUrl::parse(prefixed);
    }
    d.vcs_info.vcs = VcsKind::Git;
    if (auto oid = git_url.precise()) {
        d.vcs_info.commit_id = oid->as_str();
    }
    if (auto ref = git_url.git_reference().as_str()) {
        d.vcs_info.requested_revision = *ref;
    }
    if (git_url.lfs() == yv::git::GitLfs::Enabled) {
        d.vcs_info.git_lfs = true;
    }
    if (subdirectory) d.subdirectory = *subdirectory;
    else if (git_url.subdirectory) d.subdirectory = std::filesystem::path(*git_url.subdirectory);
    return d;
}

DirectUrl DirectUrl::from_json(const nlohmann::json& j) {
    if (!j.is_object()) {
        throw DirectUrlError(DirectUrlError::Kind::MissingField,
                             "Expected JSON object for direct_url.json");
    }
    auto url_it = j.find("url");
    if (url_it == j.end() || !url_it->is_string()) {
        throw DirectUrlError(DirectUrlError::Kind::MissingField,
                             "Missing `url` field in direct_url.json");
    }
    std::string url_str = url_it->get<std::string>();

    std::optional<std::filesystem::path> subdirectory;
    if (auto sub = j.find("subdirectory"); sub != j.end() && sub->is_string()) {
        subdirectory = std::filesystem::path(sub->get<std::string>());
    }

    if (auto vcs_it = j.find("vcs_info"); vcs_it != j.end() && vcs_it->is_object()) {
        VcsInfo info = VcsInfo::from_json(*vcs_it);
        std::string prefixed = std::string(to_string(info.vcs)) + "+" + url_str;
        DisplaySafeUrl parsed_url = DisplaySafeUrl::parse(prefixed);
        DirectUrl d;
        d.kind = Kind::VcsUrl;
        d.url = std::move(parsed_url);
        d.vcs_info = std::move(info);
        d.subdirectory = std::move(subdirectory);
        if (auto pit = j.find("path"); pit != j.end() && pit->is_string()) {
            d.path = std::filesystem::path(pit->get<std::string>());
        }
        return d;
    }

    if (auto dir_it = j.find("dir_info"); dir_it != j.end() && dir_it->is_object()) {
        DisplaySafeUrl parsed_url = DisplaySafeUrl::parse(url_str);
        DirectUrl d;
        d.kind = Kind::LocalDirectory;
        d.url = std::move(parsed_url);
        d.dir_info = DirInfo::from_json(*dir_it);
        d.subdirectory = std::move(subdirectory);
        return d;
    }

    if (auto arch_it = j.find("archive_info"); arch_it != j.end() && arch_it->is_object()) {
        DisplaySafeUrl parsed_url = DisplaySafeUrl::parse(url_str);
        DirectUrl d;
        d.kind = Kind::ArchiveUrl;
        d.url = std::move(parsed_url);
        d.archive_info = ArchiveInfo::from_json(*arch_it);
        d.subdirectory = std::move(subdirectory);
        return d;
    }

    // PEP 610 допускает отсутствие info-блока — трактуем как archive_info {}.
    DisplaySafeUrl parsed_url = DisplaySafeUrl::parse(url_str);
    DirectUrl d;
    d.kind = Kind::ArchiveUrl;
    d.url = std::move(parsed_url);
    d.subdirectory = std::move(subdirectory);
    return d;
}

DirectUrl DirectUrl::parse_json(std::string_view json_str) {
    try {
        return from_json(nlohmann::json::parse(json_str));
    } catch (const DirectUrlError&) {
        throw;
    } catch (const std::exception& e) {
        throw DirectUrlError(DirectUrlError::Kind::JsonParse,
                             std::string("Failed to parse direct_url.json: ") + e.what());
    }
}

nlohmann::json DirectUrl::to_json() const {
    nlohmann::json j = nlohmann::json::object();
    // Учётные данные в serialized direct_url.json удаляются (паритет с uv).
    DisplaySafeUrl clean_url = url.without_credentials();

    switch (kind) {
    case Kind::LocalDirectory: {
        j["url"] = std::string(clean_url.as_str());
        j["dir_info"] = dir_info.to_json();
        if (subdirectory) {
            j["subdirectory"] = subdirectory->string();
        }
        break;
    }
    case Kind::ArchiveUrl: {
        j["url"] = std::string(clean_url.as_str());
        j["archive_info"] = archive_info.to_json();
        if (subdirectory) {
            j["subdirectory"] = subdirectory->string();
        }
        break;
    }
    case Kind::VcsUrl: {
        j["url"] = strip_vcs_prefix(clean_url.as_str());
        j["vcs_info"] = vcs_info.to_json();
        if (subdirectory) {
            j["subdirectory"] = subdirectory->string();
        }
        if (path) {
            j["path"] = path->string();
        }
        break;
    }
    }
    return j;
}

std::string DirectUrl::to_string_json() const {
    return to_json().dump();
}

DirectUrl DirectUrl::read_from_path(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw DirectUrlError(DirectUrlError::Kind::MissingField,
                             "Failed to open file: " + path.string());
    }
    std::string content((std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());
    return parse_json(content);
}

std::string DirectUrl::to_url_string() const {
    std::string base;
    if (kind == Kind::VcsUrl) {
        base = std::string(url.as_str()); // с префиксом git+
    } else {
        base = std::string(url.as_str());
    }

    std::vector<std::string> fragments;
    if (subdirectory) {
        fragments.push_back("subdirectory=" + subdirectory->string());
    }
    if (kind == Kind::VcsUrl) {
        if (vcs_info.git_lfs && *vcs_info.git_lfs) {
            fragments.push_back("lfs=true");
        }
        if (path) {
            fragments.push_back("path=" + path->string());
        }
    } else if (kind == Kind::ArchiveUrl) {
        if (archive_info.hashes && !archive_info.hashes->is_empty()) {
            for (HashAlgorithm algo : preferred_hash_algorithms()) {
                if (auto val = archive_info.hashes->get(to_string(algo))) {
                    fragments.push_back(std::string(to_string(algo)) + "=" + std::string(*val));
                    break;
                }
            }
        } else if (archive_info.hash) {
            if (HashDigest::parse_url_fragment(*archive_info.hash)) {
                fragments.push_back(*archive_info.hash);
            }
        }
    }

    if (fragments.empty()) return base;
    std::string out = base;
    out += '#';
    for (std::size_t i = 0; i < fragments.size(); ++i) {
        if (i > 0) out += '&';
        out += fragments[i];
    }
    return out;
}

} // namespace yv::pypi
