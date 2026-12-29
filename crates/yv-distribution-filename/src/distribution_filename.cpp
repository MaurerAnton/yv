// Реализация yv-distribution-filename (порт uv-distribution-filename 0.14.0)
#include "yv/distribution_filename.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>

namespace yv::filename {

// ============================================================================
// Вспомогательные функции
// ============================================================================

namespace {

bool is_valid_package_name(std::string_view s) {
    if (s.empty()) return false;
    auto is_alnum = [](unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); };
    if (!is_alnum(static_cast<unsigned char>(s.front())) ||
        !is_alnum(static_cast<unsigned char>(s.back()))) {
        return false;
    }
    for (unsigned char c : s) {
        if (!(is_alnum(c) || c == '-' || c == '_' || c == '.')) {
            return false;
        }
    }
    return true;
}

/// Проверка корректности строки версии PEP 440 (защита от недобранных хвостов
/// вроде `1.2.3-gamma.3` и небезопасных символов вроде `/` или `\`).
bool is_valid_pep440_no_throw(std::string_view s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (c == '/' || c == '\\' || c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            return false;
        }
    }
    size_t pos = 0;
    auto is_digit = [&](size_t i) { return i < s.size() && s[i] >= '0' && s[i] <= '9'; };
    auto consume_digits = [&]() -> bool {
        size_t start = pos;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        return pos > start;
    };
    auto consume_ci = [&](std::string_view kw) -> bool {
        if (pos + kw.size() > s.size()) return false;
        for (size_t i = 0; i < kw.size(); ++i) {
            char c = static_cast<char>(std::tolower(static_cast<unsigned char>(s[pos + i])));
            if (c != kw[i]) return false;
        }
        pos += kw.size();
        return true;
    };

    // Необязательный префикс v / V
    if (pos < s.size() && (s[pos] == 'v' || s[pos] == 'V')) ++pos;

    // Необязательная эпоха: <digits>!
    {
        size_t saved = pos;
        if (consume_digits() && pos < s.size() && s[pos] == '!') {
            ++pos;
        } else {
            pos = saved;
        }
    }

    // Обязательная часть release: digits (. digits)*
    if (!consume_digits()) return false;
    while (pos < s.size() && s[pos] == '.') {
        size_t saved = pos;
        ++pos;
        if (!consume_digits()) {
            pos = saved;
            break;
        }
    }

    // Необязательный разделитель перед pre/post/dev: -, _, .
    auto consume_sep = [&]() {
        if (pos < s.size() && (s[pos] == '-' || s[pos] == '_' || s[pos] == '.')) ++pos;
    };

    // Pre-release: (a|alpha|b|beta|c|rc|pre|preview) [sep] [digits]
    {
        size_t saved = pos;
        consume_sep();
        bool matched = false;
        if (consume_ci("alpha") || consume_ci("beta") || consume_ci("preview") ||
            consume_ci("pre") || consume_ci("rc") || consume_ci("a") ||
            consume_ci("b") || consume_ci("c")) {
            matched = true;
        }
        if (matched) {
            consume_sep();
            consume_digits();
        } else {
            pos = saved;
        }
    }

    // Post-release: (-digits) | ([sep] (post|rev|r) [sep] [digits])
    {
        size_t saved = pos;
        if (pos < s.size() && s[pos] == '-') {
            size_t dash_pos = pos;
            ++pos;
            if (consume_digits()) {
                // -1 пост-релиз
            } else {
                pos = dash_pos;
                consume_sep();
                if (consume_ci("post") || consume_ci("rev") || consume_ci("r")) {
                    consume_sep();
                    consume_digits();
                } else {
                    pos = saved;
                }
            }
        } else {
            consume_sep();
            if (consume_ci("post") || consume_ci("rev") || consume_ci("r")) {
                consume_sep();
                consume_digits();
            } else {
                pos = saved;
            }
        }
    }

    // Dev-release: [sep] dev [sep] [digits]
    {
        size_t saved = pos;
        consume_sep();
        if (consume_ci("dev")) {
            consume_sep();
            consume_digits();
        } else {
            pos = saved;
        }
    }

    // Local version: + [alnum]+ ([._-] [alnum]+)*
    if (pos < s.size() && s[pos] == '+') {
        ++pos;
        auto consume_local_seg = [&]() -> bool {
            size_t start = pos;
            while (pos < s.size() && std::isalnum(static_cast<unsigned char>(s[pos]))) ++pos;
            return pos > start;
        };
        if (!consume_local_seg()) return false;
        while (pos < s.size() && (s[pos] == '.' || s[pos] == '_' || s[pos] == '-')) {
            ++pos;
            if (!consume_local_seg()) return false;
        }
    }

    return pos == s.size();
}

std::variant<yv::Version, std::string> parse_version_checked(std::string_view s) {
    if (!is_valid_pep440_no_throw(s)) {
        return std::string("invalid version format: ") + std::string(s);
    }
    try {
        return yv::Version::parse(s);
    } catch (const std::exception& e) {
        return std::string(e.what());
    }
}

bool is_tag_atom_byte(char c) {
    unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) != 0 || c == '_';
}

std::vector<std::string_view> split_char(std::string_view s, char delim) {
    std::vector<std::string_view> out;
    size_t start = 0;
    while (true) {
        auto pos = s.find(delim, start);
        if (pos == std::string_view::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

} // namespace

bool normalized_package_name_matches(std::string_view actual, const yv::PackageName& expected) {
    std::string mapped;
    mapped.reserve(actual.size());
    for (char c : actual) {
        if (c >= 'A' && c <= 'Z') {
            mapped.push_back(static_cast<char>(c - 'A' + 'a'));
        } else if (c == '_' || c == '.') {
            mapped.push_back('-');
        } else {
            mapped.push_back(c);
        }
    }
    return mapped == expected.normalized();
}

std::string as_dist_info_name(const yv::PackageName& name) {
    const std::string& norm = name.normalized();
    std::string out;
    out.reserve(norm.size());
    for (char c : norm) {
        out.push_back(c == '-' ? '_' : c);
    }
    return out;
}

// ============================================================================
// BuildTag
// ============================================================================

namespace {

bool is_build_tag_byte(char c) {
    unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) != 0 || c == '_' || c == '.';
}

} // namespace

std::variant<BuildTag, BuildTagError> BuildTag::parse(std::string_view s) {
    if (s.empty()) {
        return std::variant<BuildTag, BuildTagError>(
            std::in_place_type<BuildTagError>,
            BuildTagError::Kind::Empty, "must not be empty");
    }
    size_t prefix_end = std::string_view::npos;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (!is_build_tag_byte(c)) {
            return std::variant<BuildTag, BuildTagError>(
                std::in_place_type<BuildTagError>,
                BuildTagError::Kind::InvalidCharacters,
                "must contain only ASCII letters, digits, underscores, and periods");
        }
        if (prefix_end == std::string_view::npos && (c < '0' || c > '9')) {
            prefix_end = i;
        }
    }
    std::string_view prefix;
    std::optional<std::string> suffix;
    if (prefix_end == 0) {
        return std::variant<BuildTag, BuildTagError>(
            std::in_place_type<BuildTagError>,
            BuildTagError::Kind::NoLeadingDigit, "must start with a digit");
    }
    if (prefix_end == std::string_view::npos) {
        prefix = s;
    } else {
        prefix = s.substr(0, prefix_end);
        suffix.emplace(s.substr(prefix_end));
    }

    uint64_t number = 0;
    for (char c : prefix) {
        uint64_t digit = static_cast<uint64_t>(c - '0');
        if (number > (UINT64_MAX - digit) / 10) {
            return std::variant<BuildTag, BuildTagError>(
                std::in_place_type<BuildTagError>,
                BuildTagError::Kind::ParseInt, "number too large to fit in target type");
        }
        number = number * 10 + digit;
    }
    return BuildTag(number, std::move(suffix));
}

BuildTag BuildTag::parse_or_throw(std::string_view s) {
    auto res = parse(s);
    if (auto* tag = std::get_if<BuildTag>(&res)) return *tag;
    throw std::get<BuildTagError>(res);
}

std::string BuildTag::to_string() const {
    if (suffix) {
        return std::to_string(number) + *suffix;
    }
    return std::to_string(number);
}

// ============================================================================
// VariantLabel (PEP 825)
// ============================================================================

namespace {

bool is_valid_variant_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_';
}

} // namespace

std::variant<VariantLabel, InvalidVariantLabel> VariantLabel::parse(std::string_view s) {
    if (s.empty()) {
        return std::variant<VariantLabel, InvalidVariantLabel>(
            std::in_place_type<InvalidVariantLabel>,
            InvalidVariantLabel::Kind::Empty, "Variant label must not be empty");
    }
    // Проверяем побайтово, но для корректного сообщения о не-ASCII символе декодируем UTF-8
    for (size_t i = 0; i < s.size(); ) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (is_valid_variant_char(static_cast<char>(c))) {
            ++i;
            continue;
        }
        // Извлекаем символ UTF-8 (если многобайтовый)
        std::string ch_str(1, static_cast<char>(c));
        size_t len = 1;
        if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) len = 2;
        else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) len = 3;
        else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) len = 4;
        if (len > 1) ch_str.assign(s.substr(i, len));
        return std::variant<VariantLabel, InvalidVariantLabel>(
            std::in_place_type<InvalidVariantLabel>,
            InvalidVariantLabel::Kind::InvalidCharacters,
            "Variant label must contain only lowercase ASCII letters, digits, underscores, and periods, not `" +
                ch_str + "`",
            static_cast<char>(c));
    }
    return VariantLabel(std::string(s));
}

VariantLabel VariantLabel::parse_or_throw(std::string_view s) {
    auto res = parse(s);
    if (auto* v = std::get_if<VariantLabel>(&res)) return *v;
    throw std::get<InvalidVariantLabel>(res);
}

// ============================================================================
// Расширения дистрибутивов
// ============================================================================

std::string_view to_string(SourceDistExtension ext) {
    switch (ext) {
        case SourceDistExtension::TarGz: return "tar.gz";
        case SourceDistExtension::Tar: return "tar";
        case SourceDistExtension::TarBz2: return "tar.bz2";
        case SourceDistExtension::TarLz: return "tar.lz";
        case SourceDistExtension::TarLzma: return "tar.lzma";
        case SourceDistExtension::TarXz: return "tar.xz";
        case SourceDistExtension::TarZst: return "tar.zst";
        case SourceDistExtension::Tbz: return "tbz";
        case SourceDistExtension::Tgz: return "tgz";
        case SourceDistExtension::Tlz: return "tlz";
        case SourceDistExtension::Txz: return "txz";
        case SourceDistExtension::Zip: return "zip";
    }
    return "";
}

std::string_view to_string(LegacySourceDistExtension ext) {
    switch (ext) {
        case LegacySourceDistExtension::Tar: return "tar";
        case LegacySourceDistExtension::TarBz2: return "tar.bz2";
        case LegacySourceDistExtension::TarLz: return "tar.lz";
        case LegacySourceDistExtension::TarLzma: return "tar.lzma";
        case LegacySourceDistExtension::TarXz: return "tar.xz";
        case LegacySourceDistExtension::TarZst: return "tar.zst";
        case LegacySourceDistExtension::Tbz: return "tbz";
        case LegacySourceDistExtension::Tgz: return "tgz";
        case LegacySourceDistExtension::Tlz: return "tlz";
        case LegacySourceDistExtension::Txz: return "txz";
        case LegacySourceDistExtension::Zip: return "zip";
    }
    return "";
}

bool is_pep625_compliant(SourceDistExtension ext) {
    return ext == SourceDistExtension::TarGz || ext == SourceDistExtension::Zip;
}

std::string DistExtension::name() const {
    if (kind == Kind::Wheel) return "whl";
    return std::string(to_string(source_ext));
}

namespace {

// Разбиваем путь на (stem, filename, extension) как std::filesystem::path
struct PathParts {
    std::string filename;
    std::string ext;
    std::string stem;
};

PathParts split_path_parts(std::string_view path) {
    // Берём последний компонент после '/' или '\\'
    auto slash = path.find_last_of("/\\");
    std::string_view fname = (slash == std::string_view::npos) ? path : path.substr(slash + 1);
    if (fname == "." || fname == "..") {
        return {"", "", ""};
    }
    auto dot = fname.rfind('.');
    // В Rust Path::extension() не считает точку в начале имени расширением
    if (dot == std::string_view::npos || dot == 0) {
        return {std::string(fname), "", std::string(fname)};
    }
    return {
        std::string(fname),
        std::string(fname.substr(dot + 1)),
        std::string(fname.substr(0, dot)),
    };
}

bool stem_ends_with_tar(std::string_view stem) {
    // Проверяем, что расширение у stem равно "tar" без учёта регистра
    auto dot = stem.rfind('.');
    if (dot == std::string_view::npos) return false;
    auto ext = stem.substr(dot + 1);
    if (ext.size() != 3) return false;
    return std::tolower(static_cast<unsigned char>(ext[0])) == 't' &&
           std::tolower(static_cast<unsigned char>(ext[1])) == 'a' &&
           std::tolower(static_cast<unsigned char>(ext[2])) == 'r';
}

} // namespace

std::variant<SourceDistExtension, std::string> parse_source_dist_extension(const std::filesystem::path& path) {
    return parse_source_dist_extension(std::string_view(path.string()));
}

std::variant<SourceDistExtension, std::string> parse_source_dist_extension(std::string_view path) {
    PathParts parts = split_path_parts(path);
    if (parts.ext.empty()) {
        return std::variant<SourceDistExtension, std::string>(
            std::in_place_type<std::string>,
            "`.tar.gz`, `.zip`, `.tar.bz2`, `.tar.lz`, `.tar.lzma`, `.tar.xz`, `.tar.zst`, `.tar`, `.tbz`, `.tgz`, `.tlz`, or `.txz`");
    }
    std::string ext = parts.ext;
    for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (ext == "gz" && stem_ends_with_tar(parts.stem)) return SourceDistExtension::TarGz;
    if (ext == "zip") return SourceDistExtension::Zip;
    if (ext == "tar") return SourceDistExtension::Tar;
    if (ext == "tgz") return SourceDistExtension::Tgz;
    if (ext == "tbz") return SourceDistExtension::Tbz;
    if (ext == "txz") return SourceDistExtension::Txz;
    if (ext == "tlz") return SourceDistExtension::Tlz;
    if (ext == "bz2" && stem_ends_with_tar(parts.stem)) return SourceDistExtension::TarBz2;
    if (ext == "xz" && stem_ends_with_tar(parts.stem)) return SourceDistExtension::TarXz;
    if (ext == "lz" && stem_ends_with_tar(parts.stem)) return SourceDistExtension::TarLz;
    if (ext == "lzma" && stem_ends_with_tar(parts.stem)) return SourceDistExtension::TarLzma;
    if (ext == "zst" && stem_ends_with_tar(parts.stem)) return SourceDistExtension::TarZst;
    return std::variant<SourceDistExtension, std::string>(
        std::in_place_type<std::string>,
        "`.tar.gz`, `.zip`, `.tar.bz2`, `.tar.lz`, `.tar.lzma`, `.tar.xz`, `.tar.zst`, `.tar`, `.tbz`, `.tgz`, `.tlz`, or `.txz`");
}

std::variant<DistExtension, std::string> DistExtension::from_path(std::string_view path) {
    PathParts parts = split_path_parts(path);
    if (parts.ext == "whl") {
        return DistExtension::wheel();
    }
    auto sdist = parse_source_dist_extension(path);
    if (auto* ext = std::get_if<SourceDistExtension>(&sdist)) {
        return DistExtension::source(*ext);
    }
    return std::variant<DistExtension, std::string>(
        std::in_place_type<std::string>,
        "`.whl`, `.tar.gz`, `.zip`, `.tar.bz2`, `.tar.lz`, `.tar.lzma`, `.tar.xz`, `.tar.zst`, `.tar`, `.tbz`, `.tgz`, `.tlz`, or `.txz`");
}

std::variant<DistExtension, std::string> DistExtension::from_path(const std::filesystem::path& path) {
    return from_path(std::string_view(path.string()));
}

// ============================================================================
// SourceDistFilename
// ============================================================================

std::variant<SourceDistFilename, SourceDistFilenameError> SourceDistFilename::parse(
    std::string_view filename,
    SourceDistExtension extension,
    const yv::PackageName& package_name) {
    std::string ext_name = std::string(yv::filename::to_string(extension));
    std::string dot_ext = "." + ext_name;

    if (filename.size() <= dot_ext.size()) {
        return std::variant<SourceDistFilename, SourceDistFilenameError>(
            std::in_place_type<SourceDistFilenameError>,
            std::string(filename), SourceDistFilenameError::Kind::Extension,
            "File extension is invalid");
    }
    if (filename.substr(filename.size() - dot_ext.size()) != dot_ext) {
        return std::variant<SourceDistFilename, SourceDistFilenameError>(
            std::in_place_type<SourceDistFilenameError>,
            std::string(filename), SourceDistFilenameError::Kind::Extension,
            "File extension is invalid");
    }

    std::string_view stem = filename.substr(0, filename.size() - dot_ext.size());
    const std::string& norm_pkg = package_name.normalized();
    size_t pkg_len = norm_pkg.size();

    if (stem.size() <= pkg_len + 1) {
        return std::variant<SourceDistFilename, SourceDistFilenameError>(
            std::in_place_type<SourceDistFilenameError>,
            std::string(filename), SourceDistFilenameError::Kind::Filename,
            "Name doesn't start with package name " + norm_pkg, norm_pkg);
    }

    std::string_view actual_name = stem.substr(0, pkg_len);
    std::string_view rest = stem.substr(pkg_len);
    if (rest.empty() || rest[0] != '-') {
        return std::variant<SourceDistFilename, SourceDistFilenameError>(
            std::in_place_type<SourceDistFilenameError>,
            std::string(filename), SourceDistFilenameError::Kind::Filename,
            "Name doesn't start with package name " + norm_pkg, norm_pkg);
    }
    std::string_view version_str = rest.substr(1);

    if (!normalized_package_name_matches(actual_name, package_name)) {
        if (!is_valid_package_name(actual_name)) {
            return std::variant<SourceDistFilename, SourceDistFilenameError>(
                std::in_place_type<SourceDistFilenameError>,
                std::string(filename), SourceDistFilenameError::Kind::PackageName,
                "Not a valid package or extra name: \"" + std::string(actual_name) + "\"");
        }
        return std::variant<SourceDistFilename, SourceDistFilenameError>(
            std::in_place_type<SourceDistFilenameError>,
            std::string(filename), SourceDistFilenameError::Kind::Filename,
            "Name doesn't start with package name " + norm_pkg, norm_pkg);
    }

    auto ver_res = parse_version_checked(version_str);
    if (auto* err = std::get_if<std::string>(&ver_res)) {
        return std::variant<SourceDistFilename, SourceDistFilenameError>(
            std::in_place_type<SourceDistFilenameError>,
            std::string(filename), SourceDistFilenameError::Kind::Version, *err);
    }

    return SourceDistFilename{
        package_name,
        std::get<yv::Version>(ver_res),
        extension};
}

std::variant<SourceDistFilename, SourceDistFilenameError> SourceDistFilename::parse_normalized_filename(
    std::string_view filename) {
    auto ext_res = parse_source_dist_extension(filename);
    if (auto* err = std::get_if<std::string>(&ext_res)) {
        return std::variant<SourceDistFilename, SourceDistFilenameError>(
            std::in_place_type<SourceDistFilenameError>,
            std::string(filename), SourceDistFilenameError::Kind::Extension,
            "File extension is invalid");
    }
    SourceDistExtension extension = std::get<SourceDistExtension>(ext_res);
    std::string dot_ext = "." + std::string(yv::filename::to_string(extension));
    if (filename.size() <= dot_ext.size() ||
        filename.substr(filename.size() - dot_ext.size()) != dot_ext) {
        return std::variant<SourceDistFilename, SourceDistFilenameError>(
            std::in_place_type<SourceDistFilenameError>,
            std::string(filename), SourceDistFilenameError::Kind::Extension,
            "File extension is invalid");
    }
    std::string_view stem = filename.substr(0, filename.size() - dot_ext.size());
    auto dash = stem.rfind('-');
    if (dash == std::string_view::npos) {
        return std::variant<SourceDistFilename, SourceDistFilenameError>(
            std::in_place_type<SourceDistFilenameError>,
            std::string(filename), SourceDistFilenameError::Kind::Minus,
            "Missing name-version separator");
    }
    std::string_view pkg_name = stem.substr(0, dash);
    std::string_view ver_str = stem.substr(dash + 1);
    if (!is_valid_package_name(pkg_name)) {
        return std::variant<SourceDistFilename, SourceDistFilenameError>(
            std::in_place_type<SourceDistFilenameError>,
            std::string(filename), SourceDistFilenameError::Kind::PackageName,
            "Not a valid package or extra name: \"" + std::string(pkg_name) + "\"");
    }
    auto ver_res = parse_version_checked(ver_str);
    if (auto* err = std::get_if<std::string>(&ver_res)) {
        return std::variant<SourceDistFilename, SourceDistFilenameError>(
            std::in_place_type<SourceDistFilenameError>,
            std::string(filename), SourceDistFilenameError::Kind::Version, *err);
    }
    return SourceDistFilename{
        yv::PackageName(std::string(pkg_name)),
        std::get<yv::Version>(ver_res),
        extension};
}

std::string SourceDistFilename::to_string() const {
    return as_dist_info_name(name) + "-" + version.to_string() + "." +
           std::string(yv::filename::to_string(extension));
}

// ============================================================================
// EggInfoFilename
// ============================================================================

std::variant<EggInfoFilename, EggInfoFilenameError> EggInfoFilename::parse_stem(std::string_view stem) {
    auto parts = split_char(stem, '-');
    if (parts.empty() || parts[0].empty()) {
        return std::variant<EggInfoFilename, EggInfoFilenameError>(
            std::in_place_type<EggInfoFilenameError>,
            EggInfoFilenameError::Kind::MissingPackageName,
            "The `.egg-info` filename `" + std::string(stem) + ".egg-info` is missing a package name");
    }
    if (!is_valid_package_name(parts[0])) {
        return std::variant<EggInfoFilename, EggInfoFilenameError>(
            std::in_place_type<EggInfoFilenameError>,
            EggInfoFilenameError::Kind::InvalidPackageName,
            "The `.egg-info` filename `" + std::string(stem) + ".egg-info` has an invalid package name");
    }
    EggInfoFilename result;
    result.name = yv::PackageName(std::string(parts[0]));
    if (parts.size() >= 2) {
        auto ver_res = parse_version_checked(parts[1]);
        if (auto* err = std::get_if<std::string>(&ver_res)) {
            return std::variant<EggInfoFilename, EggInfoFilenameError>(
                std::in_place_type<EggInfoFilenameError>,
                EggInfoFilenameError::Kind::InvalidVersion,
                "The `.egg-info` filename `" + std::string(stem) + ".egg-info` has an invalid version: " + *err);
        }
        result.version = std::get<yv::Version>(ver_res);
    }
    return result;
}

std::variant<EggInfoFilename, EggInfoFilenameError> EggInfoFilename::parse(std::string_view filename) {
    constexpr std::string_view kSuffix = ".egg-info";
    if (filename.size() < kSuffix.size() ||
        filename.substr(filename.size() - kSuffix.size()) != kSuffix) {
        return std::variant<EggInfoFilename, EggInfoFilenameError>(
            std::in_place_type<EggInfoFilenameError>,
            EggInfoFilenameError::Kind::InvalidExtension,
            "The filename `" + std::string(filename) + "` does not end in `.egg-info`");
    }
    return parse_stem(filename.substr(0, filename.size() - kSuffix.size()));
}

// ============================================================================
// WheelFilename
// ============================================================================

WheelFilename::WheelFilename(yv::PackageName name,
                             yv::Version version,
                             yv::tags::LanguageTag python_tag,
                             yv::tags::AbiTag abi_tag,
                             yv::tags::PlatformTag platform_tag)
    : name(std::move(name)),
      version(std::move(version)),
      build_tag_value(std::nullopt),
      python_tags{python_tag},
      abi_tags{abi_tag},
      platform_tags{platform_tag},
      variant_label(std::nullopt),
      repr(),
      has_repr(false) {}

namespace {

std::variant<std::vector<yv::tags::LanguageTag>, std::string> parse_lang_tags(std::string_view comp) {
    if (comp.empty()) return std::string("empty");
    std::vector<yv::tags::LanguageTag> out;
    for (auto atom : split_char(comp, '.')) {
        if (atom.empty()) return std::string("empty");
        for (char c : atom) {
            if (!is_tag_atom_byte(c)) return std::string("invalid_char");
        }
        auto r = yv::tags::LanguageTag::parse(atom);
        if (auto* t = std::get_if<yv::tags::LanguageTag>(&r)) {
            out.push_back(*t);
        }
    }
    return out;
}

std::variant<std::vector<yv::tags::AbiTag>, std::string> parse_abi_tags(std::string_view comp) {
    if (comp.empty()) return std::string("empty");
    std::vector<yv::tags::AbiTag> out;
    for (auto atom : split_char(comp, '.')) {
        if (atom.empty()) return std::string("empty");
        for (char c : atom) {
            if (!is_tag_atom_byte(c)) return std::string("invalid_char");
        }
        auto r = yv::tags::AbiTag::parse(atom);
        if (auto* t = std::get_if<yv::tags::AbiTag>(&r)) {
            out.push_back(*t);
        }
    }
    return out;
}

std::variant<std::vector<yv::tags::PlatformTag>, std::string> parse_plat_tags(std::string_view comp) {
    if (comp.empty()) return std::string("empty");
    std::vector<yv::tags::PlatformTag> out;
    for (auto atom : split_char(comp, '.')) {
        if (atom.empty()) return std::string("empty");
        for (char c : atom) {
            if (!is_tag_atom_byte(c)) return std::string("invalid_char");
        }
        auto r = yv::tags::PlatformTag::parse(atom);
        if (auto* t = std::get_if<yv::tags::PlatformTag>(&r)) {
            out.push_back(*t);
        }
    }
    return out;
}

std::variant<WheelFilename, WheelFilenameError> parse_wheel_impl(
    std::string_view stem,
    std::string_view filename,
    const yv::PackageName* hint) {
    auto err_invalid = [&](const std::string& reason) {
        return std::variant<WheelFilename, WheelFilenameError>(
            std::in_place_type<WheelFilenameError>,
            WheelFilenameError::Kind::InvalidWheelFileName,
            "The wheel filename `" + std::string(filename) + "` is invalid: " + reason);
    };

    // Разбиваем на позиции дефисов
    std::vector<size_t> dashes;
    for (size_t i = 0; i < stem.size(); ++i) {
        if (stem[i] == '-') dashes.push_back(i);
    }
    if (dashes.size() < 1) return err_invalid("Must have a version");
    if (dashes.size() < 2) return err_invalid("Must have a Python tag");
    if (dashes.size() < 3) return err_invalid("Must have an ABI tag");
    if (dashes.size() < 4) return err_invalid("Must have a platform tag");

    // Число компонентов = dashes.size() + 1
    size_t n_components = dashes.size() + 1;
    if (n_components > 7) {
        return err_invalid("Must have 5 to 7 components, but has more");
    }

    std::string_view name_sv;
    std::string_view version_sv;
    std::optional<std::string_view> build_tag_sv;
    std::string_view python_tag_sv;
    std::string_view abi_tag_sv;
    std::string_view platform_tag_sv;
    std::optional<std::string_view> variant_sv;

    if (n_components == 5) {
        name_sv = stem.substr(0, dashes[0]);
        version_sv = stem.substr(dashes[0] + 1, dashes[1] - dashes[0] - 1);
        python_tag_sv = stem.substr(dashes[1] + 1, dashes[2] - dashes[1] - 1);
        abi_tag_sv = stem.substr(dashes[2] + 1, dashes[3] - dashes[2] - 1);
        platform_tag_sv = stem.substr(dashes[3] + 1);
    } else if (n_components == 6) {
        // Проверяем, является ли 3-й компонент build-тегом (начинается с цифры)
        std::string_view comp3 = stem.substr(dashes[1] + 1, dashes[2] - dashes[1] - 1);
        name_sv = stem.substr(0, dashes[0]);
        version_sv = stem.substr(dashes[0] + 1, dashes[1] - dashes[0] - 1);
        if (!comp3.empty() && comp3[0] >= '0' && comp3[0] <= '9') {
            build_tag_sv = comp3;
            python_tag_sv = stem.substr(dashes[2] + 1, dashes[3] - dashes[2] - 1);
            abi_tag_sv = stem.substr(dashes[3] + 1, dashes[4] - dashes[3] - 1);
            platform_tag_sv = stem.substr(dashes[4] + 1);
            variant_sv = std::nullopt;
        } else {
            build_tag_sv = std::nullopt;
            python_tag_sv = comp3;
            abi_tag_sv = stem.substr(dashes[2] + 1, dashes[3] - dashes[2] - 1);
            platform_tag_sv = stem.substr(dashes[3] + 1, dashes[4] - dashes[3] - 1);
            variant_sv = stem.substr(dashes[4] + 1);
        }
    } else {
        // 7 компонентов: name-ver-build-py-abi-plat-variant
        name_sv = stem.substr(0, dashes[0]);
        version_sv = stem.substr(dashes[0] + 1, dashes[1] - dashes[0] - 1);
        build_tag_sv = stem.substr(dashes[1] + 1, dashes[2] - dashes[1] - 1);
        python_tag_sv = stem.substr(dashes[2] + 1, dashes[3] - dashes[2] - 1);
        abi_tag_sv = stem.substr(dashes[3] + 1, dashes[4] - dashes[3] - 1);
        platform_tag_sv = stem.substr(dashes[4] + 1, dashes[5] - dashes[4] - 1);
        variant_sv = stem.substr(dashes[5] + 1);
    }

    if (!python_tag_sv.empty() && python_tag_sv[0] >= '0' && python_tag_sv[0] <= '9') {
        return err_invalid("Python tag must not start with a digit");
    }

    yv::PackageName pkg_name;
    if (hint != nullptr && normalized_package_name_matches(name_sv, *hint)) {
        pkg_name = *hint;
    } else {
        if (!is_valid_package_name(name_sv)) {
            return std::variant<WheelFilename, WheelFilenameError>(
                std::in_place_type<WheelFilenameError>,
                WheelFilenameError::Kind::InvalidPackageName,
                "The wheel filename `" + std::string(filename) + "` has an invalid package name");
        }
        pkg_name = yv::PackageName(std::string(name_sv));
    }

    auto ver_res = parse_version_checked(version_sv);
    if (auto* ver_err = std::get_if<std::string>(&ver_res)) {
        return std::variant<WheelFilename, WheelFilenameError>(
            std::in_place_type<WheelFilenameError>,
            WheelFilenameError::Kind::InvalidVersion,
            "The wheel filename `" + std::string(filename) + "` has an invalid version: " + *ver_err);
    }

    std::optional<BuildTag> build_tag;
    if (build_tag_sv) {
        auto bt_res = BuildTag::parse(*build_tag_sv);
        if (auto* bt_err = std::get_if<BuildTagError>(&bt_res)) {
            return std::variant<WheelFilename, WheelFilenameError>(
                std::in_place_type<WheelFilenameError>,
                WheelFilenameError::Kind::InvalidBuildTag,
                "The wheel filename `" + std::string(filename) + "` has an invalid build tag: " + bt_err->what());
        }
        build_tag = std::get<BuildTag>(bt_res);
    }

    std::optional<VariantLabel> variant;
    if (variant_sv) {
        auto vl_res = VariantLabel::parse(*variant_sv);
        if (auto* vl_err = std::get_if<InvalidVariantLabel>(&vl_res)) {
            return std::variant<WheelFilename, WheelFilenameError>(
                std::in_place_type<WheelFilenameError>,
                WheelFilenameError::Kind::InvalidVariantLabel,
                "The wheel filename `" + std::string(filename) + "` has an invalid variant label: " + vl_err->what());
        }
        variant = std::get<VariantLabel>(vl_res);
    }

    auto py_res = parse_lang_tags(python_tag_sv);
    if (auto* err = std::get_if<std::string>(&py_res)) {
        return err_invalid("Tag components must contain only ASCII letters, digits, underscores, and periods");
    }
    auto abi_res = parse_abi_tags(abi_tag_sv);
    if (auto* err = std::get_if<std::string>(&abi_res)) {
        return err_invalid("Tag components must contain only ASCII letters, digits, underscores, and periods");
    }
    auto plat_res = parse_plat_tags(platform_tag_sv);
    if (auto* err = std::get_if<std::string>(&plat_res)) {
        return err_invalid("Tag components must contain only ASCII letters, digits, underscores, and periods");
    }

    WheelFilename wf;
    wf.name = std::move(pkg_name);
    wf.version = std::get<yv::Version>(ver_res);
    wf.build_tag_value = std::move(build_tag);
    wf.python_tags = std::get<std::vector<yv::tags::LanguageTag>>(py_res);
    wf.abi_tags = std::get<std::vector<yv::tags::AbiTag>>(abi_res);
    wf.platform_tags = std::get<std::vector<yv::tags::PlatformTag>>(plat_res);
    wf.variant_label = std::move(variant);

    // Определяем, можно ли использовать компактное представление (small)
    bool has_dot = python_tag_sv.find('.') != std::string_view::npos ||
                   abi_tag_sv.find('.') != std::string_view::npos ||
                   platform_tag_sv.find('.') != std::string_view::npos;
    bool all_recognized =
        wf.python_tags.size() == 1 && wf.abi_tags.size() == 1 && wf.platform_tags.size() == 1;
    bool use_small = !wf.build_tag_value.has_value() &&
                     !wf.variant_label.has_value() &&
                     !has_dot &&
                     all_recognized;
    if (use_small) {
        wf.has_repr = false;
    } else {
        wf.has_repr = true;
        wf.repr = std::string(stem.substr(dashes[1] + 1));
    }

    return wf;
}

} // namespace

std::variant<WheelFilename, WheelFilenameError> WheelFilename::parse(std::string_view filename) {
    if (filename.size() < 4 || filename.substr(filename.size() - 4) != ".whl") {
        return std::variant<WheelFilename, WheelFilenameError>(
            std::in_place_type<WheelFilenameError>,
            WheelFilenameError::Kind::InvalidWheelFileName,
            "The wheel filename `" + std::string(filename) + "` is invalid: Must end with .whl");
    }
    return parse_wheel_impl(filename.substr(0, filename.size() - 4), filename, nullptr);
}

std::variant<WheelFilename, WheelFilenameError> WheelFilename::parse_with_hint(
    std::string_view filename, const yv::PackageName& hint) {
    if (filename.size() < 4 || filename.substr(filename.size() - 4) != ".whl") {
        return std::variant<WheelFilename, WheelFilenameError>(
            std::in_place_type<WheelFilenameError>,
            WheelFilenameError::Kind::InvalidWheelFileName,
            "The wheel filename `" + std::string(filename) + "` is invalid: Must end with .whl");
    }
    return parse_wheel_impl(filename.substr(0, filename.size() - 4), filename, &hint);
}

std::variant<WheelFilename, WheelFilenameError> WheelFilename::parse_from_stem(std::string_view stem) {
    PathParts parts = split_path_parts(stem);
    if (parts.ext.size() == 3 &&
        std::tolower(static_cast<unsigned char>(parts.ext[0])) == 'w' &&
        std::tolower(static_cast<unsigned char>(parts.ext[1])) == 'h' &&
        std::tolower(static_cast<unsigned char>(parts.ext[2])) == 'l') {
        return std::variant<WheelFilename, WheelFilenameError>(
            std::in_place_type<WheelFilenameError>,
            WheelFilenameError::Kind::UnexpectedExtension,
            "The wheel stem `" + std::string(stem) + "` has an unexpected extension");
    }
    return parse_wheel_impl(stem, stem, nullptr);
}

std::string WheelFilename::stem() const {
    std::string tag_str = has_repr
                              ? repr
                              : (python_tags[0].to_string() + "-" + abi_tags[0].to_string() + "-" +
                                 platform_tags[0].to_string());
    return as_dist_info_name(name) + "-" + version.to_string() + "-" + tag_str;
}

std::string WheelFilename::to_string() const {
    return stem() + ".whl";
}

bool WheelFilename::is_pure_python() const {
    if (abi_tags.size() != 1 || abi_tags[0].kind != yv::tags::AbiKind::None) {
        return false;
    }
    if (platform_tags.size() != 1 || platform_tags[0].kind != yv::tags::PlatformTagKind::Any) {
        return false;
    }
    return true;
}

std::string WheelFilename::cache_key() const {
    constexpr size_t kMaxLen = 64;
    std::string tag_str = has_repr
                              ? repr
                              : (python_tags[0].to_string() + "-" + abi_tags[0].to_string() + "-" +
                                 platform_tags[0].to_string());
    std::string full = version.to_string() + "-" + tag_str;
    if (full.size() <= kMaxLen) {
        return full;
    }
    std::string digest = yv::cache_key::cache_digest(std::string_view(tag_str));
    size_t version_width = kMaxLen - 1 - 16; // 47
    std::string ver = version.to_string();
    if (ver.size() > version_width) {
        ver.resize(version_width);
    }
    while (!ver.empty() && (ver.back() == '.' || ver.back() == '+')) {
        ver.pop_back();
    }
    return ver + "-" + digest;
}

yv::tags::TagCompatibility WheelFilename::tag_compatibility(const yv::tags::Tags& compatible_tags) const {
    yv::tags::CompressedTags ct{
        python_tags,
        abi_tags,
        platform_tags};
    if (!has_repr && python_tags.size() == 1 && abi_tags.size() == 1 && platform_tags.size() == 1) {
        return compatible_tags.compatibility_tag(python_tags[0], abi_tags[0], platform_tags[0]);
    }
    return compatible_tags.compatibility(ct);
}

yv::tags::TagCompatibility WheelFilename::compatibility(const yv::tags::Tags& compatible_tags) const {
    if (variant_label.has_value()) {
        return yv::tags::TagCompatibility::make_incompatible(yv::tags::IncompatibleTag::Variant);
    }
    return tag_compatibility(compatible_tags);
}

bool WheelFilename::is_compatible(const yv::tags::Tags& compatible_tags) const {
    return !variant_label.has_value() && compatibility(compatible_tags).is_compatible();
}

bool WheelFilename::operator==(const WheelFilename& other) const {
    if (name.normalized() != other.name.normalized()) return false;
    if (!(version == other.version)) return false;
    if (build_tag_value != other.build_tag_value) return false;
    if (variant_label != other.variant_label) return false;
    if (to_string() != other.to_string()) return false;
    return true;
}

std::strong_ordering WheelFilename::operator<=>(const WheelFilename& other) const {
    if (auto cmp = name.normalized() <=> other.name.normalized(); cmp != 0) return cmp;
    if (auto cmp = version <=> other.version; cmp != 0) return cmp;
    if (auto cmp = build_tag_value <=> other.build_tag_value; cmp != 0) return cmp;
    if (auto cmp = python_tags <=> other.python_tags; cmp != 0) return cmp;
    if (auto cmp = abi_tags <=> other.abi_tags; cmp != 0) return cmp;
    if (auto cmp = platform_tags <=> other.platform_tags; cmp != 0) return cmp;
    if (auto cmp = variant_label <=> other.variant_label; cmp != 0) return cmp;
    return repr <=> other.repr;
}

// ============================================================================
// ExpandedTags
// ============================================================================

std::variant<ExpandedTags, ExpandedTagError> ExpandedTags::parse_single(std::string_view tag) {
    if (tag.empty()) {
        return std::variant<ExpandedTags, ExpandedTagError>(
            std::in_place_type<ExpandedTagError>,
            ExpandedTagError::Kind::MissingLanguageTag,
            "The wheel tag \"" + std::string(tag) + "\" is missing a language tag");
    }
    auto d1 = tag.find('-');
    if (d1 == std::string_view::npos) {
        return std::variant<ExpandedTags, ExpandedTagError>(
            std::in_place_type<ExpandedTagError>,
            ExpandedTagError::Kind::MissingAbiTag,
            "The wheel tag \"" + std::string(tag) + "\" is missing an ABI tag");
    }
    auto d2 = tag.find('-', d1 + 1);
    if (d2 == std::string_view::npos) {
        return std::variant<ExpandedTags, ExpandedTagError>(
            std::in_place_type<ExpandedTagError>,
            ExpandedTagError::Kind::MissingPlatformTag,
            "The wheel tag \"" + std::string(tag) + "\" is missing a platform tag");
    }
    if (tag.find('-', d2 + 1) != std::string_view::npos) {
        return std::variant<ExpandedTags, ExpandedTagError>(
            std::in_place_type<ExpandedTagError>,
            ExpandedTagError::Kind::ExtraSegment,
            "The wheel tag \"" + std::string(tag) + "\" contains too many segments");
    }

    Entry entry;
    entry.repr = std::string(tag);
    for (auto atom : split_char(tag.substr(0, d1), '.')) {
        auto r = yv::tags::LanguageTag::parse(atom);
        if (auto* t = std::get_if<yv::tags::LanguageTag>(&r)) entry.python_tags.push_back(*t);
    }
    for (auto atom : split_char(tag.substr(d1 + 1, d2 - d1 - 1), '.')) {
        auto r = yv::tags::AbiTag::parse(atom);
        if (auto* t = std::get_if<yv::tags::AbiTag>(&r)) entry.abi_tags.push_back(*t);
    }
    for (auto atom : split_char(tag.substr(d2 + 1), '.')) {
        auto r = yv::tags::PlatformTag::parse(atom);
        if (auto* t = std::get_if<yv::tags::PlatformTag>(&r)) entry.platform_tags.push_back(*t);
    }

    ExpandedTags result;
    result.entries.push_back(std::move(entry));
    return result;
}

std::variant<ExpandedTags, ExpandedTagError> ExpandedTags::parse(
    const std::vector<std::string_view>& tag_list) {
    ExpandedTags result;
    for (auto t : tag_list) {
        auto single = parse_single(t);
        if (auto* err = std::get_if<ExpandedTagError>(&single)) {
            return std::variant<ExpandedTags, ExpandedTagError>(
                std::in_place_type<ExpandedTagError>, *err);
        }
        auto& st = std::get<ExpandedTags>(single);
        result.entries.insert(
            result.entries.end(),
            std::make_move_iterator(st.entries.begin()),
            std::make_move_iterator(st.entries.end()));
    }
    return result;
}

bool ExpandedTags::is_compatible(const yv::tags::Tags& compatible_tags) const {
    for (const auto& e : entries) {
        yv::tags::CompressedTags ct{e.python_tags, e.abi_tags, e.platform_tags};
        if (compatible_tags.is_compatible(ct)) return true;
    }
    return false;
}

yv::tags::TagCompatibility ExpandedTags::compatibility(const yv::tags::Tags& compatible_tags) const {
    if (entries.empty()) {
        return yv::tags::TagCompatibility::make_incompatible(yv::tags::IncompatibleTag::Invalid);
    }
    yv::tags::TagCompatibility best =
        yv::tags::TagCompatibility::make_incompatible(yv::tags::IncompatibleTag::Invalid);
    for (const auto& e : entries) {
        yv::tags::CompressedTags ct{e.python_tags, e.abi_tags, e.platform_tags};
        auto comp = compatible_tags.compatibility(ct);
        if (comp > best) best = comp;
    }
    return best;
}

// ============================================================================
// DistFilename
// ============================================================================

std::variant<DistFilename, DistFilenameError> DistFilename::try_from_filename_with_reason(
    std::string_view filename, const yv::PackageName& package_name) {
    auto ext_res = DistExtension::from_path(filename);
    if (auto* ext_err = std::get_if<std::string>(&ext_res)) {
        return std::variant<DistFilename, DistFilenameError>(
            std::in_place_type<DistFilenameError>,
            DistFilenameError::Kind::NoRecognizedExtension,
            "not a wheel or source distribution archive (expected one of " + *ext_err + ")");
    }
    DistExtension ext = std::get<DistExtension>(ext_res);
    if (ext.is_wheel()) {
        auto whl_res = WheelFilename::parse_with_hint(filename, package_name);
        if (auto* err = std::get_if<WheelFilenameError>(&whl_res)) {
            return std::variant<DistFilename, DistFilenameError>(
                std::in_place_type<DistFilenameError>,
                DistFilenameError::Kind::InvalidWheel, err->what());
        }
        WheelFilename wf = std::get<WheelFilename>(whl_res);
        if (wf.name.normalized() != package_name.normalized()) {
            DistFilenameError e(
                DistFilenameError::Kind::WheelNameMismatch,
                "wheel name `" + wf.name.normalized() +
                    "` does not match expected name `" + package_name.normalized() + "`");
            e.expected = package_name;
            e.actual = wf.name;
            return std::variant<DistFilename, DistFilenameError>(
                std::in_place_type<DistFilenameError>, std::move(e));
        }
        return DistFilename(std::move(wf));
    } else {
        auto sdist_res = SourceDistFilename::parse(filename, ext.source_ext, package_name);
        if (auto* err = std::get_if<SourceDistFilenameError>(&sdist_res)) {
            return std::variant<DistFilename, DistFilenameError>(
                std::in_place_type<DistFilenameError>,
                DistFilenameError::Kind::InvalidSourceDist, err->what());
        }
        return DistFilename(std::get<SourceDistFilename>(sdist_res));
    }
}

std::optional<DistFilename> DistFilename::try_from_filename(
    std::string_view filename, const yv::PackageName& package_name) {
    auto res = try_from_filename_with_reason(filename, package_name);
    if (auto* df = std::get_if<DistFilename>(&res)) return *df;
    return std::nullopt;
}

std::optional<DistFilename> DistFilename::try_from_normalized_filename(std::string_view filename) {
    auto ext_res = DistExtension::from_path(filename);
    if (auto* ext_err = std::get_if<std::string>(&ext_res)) {
        (void)ext_err;
        return std::nullopt;
    }
    DistExtension ext = std::get<DistExtension>(ext_res);
    if (ext.is_wheel()) {
        auto whl = WheelFilename::parse(filename);
        if (auto* w = std::get_if<WheelFilename>(&whl)) return DistFilename(*w);
        return std::nullopt;
    }
    auto sdist = SourceDistFilename::parse_normalized_filename(filename);
    if (auto* s = std::get_if<SourceDistFilename>(&sdist)) return DistFilename(*s);
    return std::nullopt;
}

const yv::PackageName& DistFilename::name() const {
    if (is_source()) return std::get<SourceDistFilename>(value).name;
    return std::get<WheelFilename>(value).name;
}

const yv::Version& DistFilename::version() const {
    if (is_source()) return std::get<SourceDistFilename>(value).version;
    return std::get<WheelFilename>(value).version;
}

std::string DistFilename::to_string() const {
    if (is_source()) return std::get<SourceDistFilename>(value).to_string();
    return std::get<WheelFilename>(value).to_string();
}

} // namespace yv::filename
