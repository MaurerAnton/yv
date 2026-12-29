// Реализация базовых моделей uv.lock и вспомогательных сериализаторов.

#include "yv/lock/model.hpp"

#include <sstream>
#include <string>

namespace yv::lock {

namespace {

// Экранирование строки для TOML basic string ("...").
std::string escape_toml_basic_string(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\b': out += "\\b"; break;
            case '\t': out += "\\t"; break;
            case '\n': out += "\\n"; break;
            case '\f': out += "\\f"; break;
            case '\r': out += "\\r"; break;
            default:
                if (c < 0x20 || c == 0x7f) {
                    static constexpr char hex[] = "0123456789abcdef";
                    out += "\\u00";
                    out.push_back(hex[(c >> 4) & 0x0f]);
                    out.push_back(hex[c & 0x0f]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::string escape_toml_single_line_literal(std::string_view s) {
    return escape_toml_basic_string(s);
}

} // namespace

std::string extract_url_filename(std::string_view url) {
    // Отсекаем query-строку и фрагмент (#sha256=...)
    std::size_t end = url.find_first_of("?#");
    std::string_view path = (end == std::string_view::npos) ? url : url.substr(0, end);
    std::size_t slash = path.rfind('/');
    std::string_view fname = (slash == std::string_view::npos) ? path : path.substr(slash + 1);
    // URL-декодирование %XX для пробелов, плюсов и т. п.
    std::string decoded;
    decoded.reserve(fname.size());
    for (std::size_t i = 0; i < fname.size(); ++i) {
        if (fname[i] == '%' && i + 2 < fname.size()) {
            auto hex_val = [](char ch) -> int {
                if (ch >= '0' && ch <= '9') return ch - '0';
                if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
                if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
                return -1;
            };
            int hi = hex_val(fname[i + 1]);
            int lo = hex_val(fname[i + 2]);
            if (hi >= 0 && lo >= 0) {
                decoded.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        decoded.push_back(fname[i]);
    }
    return decoded;
}

// ============================================================================
// Source
// ============================================================================

std::string_view Source::kind_str() const noexcept {
    switch (kind) {
        case Kind::Registry:  return "registry";
        case Kind::Virtual:   return "virtual";
        case Kind::Editable:  return "editable";
        case Kind::Directory: return "directory";
        case Kind::Path:      return "path";
        case Kind::Git:       return "git";
        case Kind::Url:       return "url";
    }
    return "registry";
}

std::string Source::to_inline_body() const {
    std::ostringstream oss;
    oss << kind_str() << " = " << escape_toml_basic_string(value);
    if (subdirectory.has_value() && !subdirectory->empty()) {
        oss << ", subdirectory = " << escape_toml_basic_string(*subdirectory);
    }
    return oss.str();
}

std::string Source::to_toml() const {
    return "{ " + to_inline_body() + " }";
}

std::strong_ordering Source::operator<=>(const Source& o) const {
    if (auto c = static_cast<std::uint8_t>(kind) <=> static_cast<std::uint8_t>(o.kind); c != 0) {
        return c;
    }
    if (auto c = value <=> o.value; c != 0) {
        return c;
    }
    return subdirectory <=> o.subdirectory;
}

// ============================================================================
// Wheel
// ============================================================================

std::string Wheel::filename() const {
    return extract_url_filename(url);
}

std::optional<yv::filename::WheelFilename> Wheel::parsed_filename() const {
    const std::string fname = filename();
    if (fname.empty()) return std::nullopt;
    auto res = yv::filename::WheelFilename::parse(fname);
    if (std::holds_alternative<yv::filename::WheelFilename>(res)) {
        return std::get<yv::filename::WheelFilename>(std::move(res));
    }
    // Повторная попытка с отрезанным build/variant или упрощённым путём
    auto dot = fname.rfind('.');
    if (dot != std::string::npos) {
        auto stem_res = yv::filename::WheelFilename::parse_from_stem(fname.substr(0, dot));
        if (std::holds_alternative<yv::filename::WheelFilename>(stem_res)) {
            return std::get<yv::filename::WheelFilename>(std::move(stem_res));
        }
    }
    // Попытка разобрать по имени пакета (из первого компонента файла)
    auto first_dash = fname.find('-');
    if (first_dash != std::string::npos) {
        if (auto pkg = yv::PackageName::try_parse(fname.substr(0, first_dash))) {
            auto hinted = yv::filename::WheelFilename::parse_with_hint(fname, *pkg);
            if (std::holds_alternative<yv::filename::WheelFilename>(hinted)) {
                return std::get<yv::filename::WheelFilename>(std::move(hinted));
            }
        }
    }
    return std::nullopt;
}

std::strong_ordering Wheel::operator<=>(const Wheel& o) const {
    if (auto c = url <=> o.url; c != 0) return c;
    if (auto c = hash <=> o.hash; c != 0) return c;
    if (auto c = size <=> o.size; c != 0) return c;
    return upload_time <=> o.upload_time;
}

// ============================================================================
// Sdist
// ============================================================================

std::string Sdist::filename() const {
    if (path.has_value() && !path->empty()) {
        auto slash = path->rfind('/');
        return (slash == std::string::npos) ? *path : path->substr(slash + 1);
    }
    return extract_url_filename(url);
}

std::strong_ordering Sdist::operator<=>(const Sdist& o) const {
    if (auto c = url <=> o.url; c != 0) return c;
    if (auto c = hash <=> o.hash; c != 0) return c;
    if (auto c = size <=> o.size; c != 0) return c;
    if (auto c = upload_time <=> o.upload_time; c != 0) return c;
    return path <=> o.path;
}

// ============================================================================
// Dependency
// ============================================================================

std::strong_ordering Dependency::operator<=>(const Dependency& o) const {
    if (auto c = name <=> o.name; c != 0) return c;
    if (auto c = version <=> o.version; c != 0) return c;
    if (source.has_value() && o.source.has_value()) {
        if (auto c = *source <=> *o.source; c != 0) return c;
    } else if (source.has_value() != o.source.has_value()) {
        return source.has_value() ? std::strong_ordering::greater
                                  : std::strong_ordering::less;
    }
    if (auto c = extra <=> o.extra; c != 0) return c;
    if (auto c = marker <=> o.marker; c != 0) return c;
    return specifier <=> o.specifier;
}

// ============================================================================
// Package
// ============================================================================

std::strong_ordering Package::operator<=>(const Package& o) const {
    // Канонический порядок uv.lock: нормализованное имя -> версия -> источник.
    std::string n1 = yv::PackageName::normalize(name);
    std::string n2 = yv::PackageName::normalize(o.name);
    if (auto c = n1 <=> n2; c != 0) return c;
    if (auto c = version <=> o.version; c != 0) return c;
    return source <=> o.source;
}

} // namespace yv::lock
