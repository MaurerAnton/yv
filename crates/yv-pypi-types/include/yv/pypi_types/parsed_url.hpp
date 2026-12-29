#pragma once

// yv-pypi-types: разобранные URL источников (ParsedUrl / VerbatimParsedUrl)
// Порт uv-pypi-types::parsed_url
// Пространство имён: yv::pypi

#include "yv/distribution_filename.hpp"
#include "yv/git_types.hpp"
#include "yv/redacted.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>

namespace yv::pypi {

// ============================================================================
// Ошибки разбора URL
// ============================================================================

struct ParsedUrlError : std::runtime_error {
    enum class Kind : uint8_t {
        Url,
        VerbatimUrl,
        MissingGitPrefix,
        MissingExtensionUrl,
        MissingExtensionPath,
    };

    Kind kind{Kind::Url};
    std::string url;

    ParsedUrlError(Kind k, const std::string& msg, std::string u = {})
        : std::runtime_error(msg), kind(k), url(std::move(u)) {}
};

struct MakeEditableError : std::runtime_error {
    enum class Kind : uint8_t {
        LocalArchive,
        RemoteArchive,
        Git,
    };

    Kind kind{Kind::Git};

    MakeEditableError(Kind k, const std::string& msg)
        : std::runtime_error(msg), kind(k) {}
};

// ============================================================================
// Специализированные URL
// ============================================================================

/// Локальный путь к файлу (архиву или дистрибутиву).
struct ParsedPathUrl {
    DisplaySafeUrl url;
    std::filesystem::path install_path;
    yv::filename::DistExtension ext{yv::filename::DistExtension::wheel()};

    bool operator==(const ParsedPathUrl&) const = default;
    std::strong_ordering operator<=>(const ParsedPathUrl& o) const {
        if (auto c = url <=> o.url; c != 0) return c;
        if (auto c = install_path.generic_string() <=> o.install_path.generic_string(); c != 0) return c;
        return ext.as_str() <=> o.ext.as_str();
    }
};

/// Локальный каталог (возможно редактируемый или виртуальный).
struct ParsedDirectoryUrl {
    DisplaySafeUrl url;
    std::filesystem::path install_path;
    std::optional<bool> editable;
    std::optional<std::string> virtual_path;

    bool is_editable() const noexcept { return editable.value_or(false); }

    bool operator==(const ParsedDirectoryUrl&) const = default;
    std::strong_ordering operator<=>(const ParsedDirectoryUrl& o) const {
        if (auto c = url <=> o.url; c != 0) return c;
        if (auto c = install_path.generic_string() <=> o.install_path.generic_string(); c != 0) return c;
        if (auto c = editable <=> o.editable; c != 0) return c;
        return virtual_path <=> o.virtual_path;
    }
};

/// Git-репозиторий.
struct ParsedGitUrl {
    yv::git::GitUrl url;
    std::filesystem::path install_path;

    bool operator==(const ParsedGitUrl&) const = default;
    std::strong_ordering operator<=>(const ParsedGitUrl& o) const {
        if (auto c = url <=> o.url; c != 0) return c;
        return install_path.generic_string() <=> o.install_path.generic_string();
    }
};

/// Удалённый или локальный архив по URL.
struct ParsedArchiveUrl {
    DisplaySafeUrl url;
    std::filesystem::path install_path;
    std::optional<std::filesystem::path> subdirectory;

    bool operator==(const ParsedArchiveUrl&) const = default;
    std::strong_ordering operator<=>(const ParsedArchiveUrl& o) const {
        if (auto c = url <=> o.url; c != 0) return c;
        if (auto c = install_path.generic_string() <=> o.install_path.generic_string(); c != 0) return c;
        const std::string a = subdirectory ? subdirectory->generic_string() : std::string{};
        const std::string b = o.subdirectory ? o.subdirectory->generic_string() : std::string{};
        if (subdirectory.has_value() != o.subdirectory.has_value()) {
            return subdirectory.has_value() <=> o.subdirectory.has_value();
        }
        return a <=> b;
    }
};

// ============================================================================
// ParsedUrl
// ============================================================================

/// Разобранный URL источника дистрибутива: путь, каталог, Git или архив.
class ParsedUrl {
public:
    using Variant = std::variant<
        ParsedPathUrl,
        ParsedDirectoryUrl,
        ParsedGitUrl,
        ParsedArchiveUrl
    >;

    ParsedUrl() : value_(ParsedArchiveUrl{}) {}
    ParsedUrl(ParsedPathUrl v) : value_(std::move(v)) {}
    ParsedUrl(ParsedDirectoryUrl v) : value_(std::move(v)) {}
    ParsedUrl(ParsedGitUrl v) : value_(std::move(v)) {}
    ParsedUrl(ParsedArchiveUrl v) : value_(std::move(v)) {}

    bool is_path() const noexcept { return std::holds_alternative<ParsedPathUrl>(value_); }
    bool is_directory() const noexcept { return std::holds_alternative<ParsedDirectoryUrl>(value_); }
    bool is_git() const noexcept { return std::holds_alternative<ParsedGitUrl>(value_); }
    bool is_archive() const noexcept { return std::holds_alternative<ParsedArchiveUrl>(value_); }

    const Variant& variant() const noexcept { return value_; }

    /// Каталог называется редактируемым, если `editable == true` или задан `virtual_path`.
    bool is_editable() const;

    /// Превратить локальный каталог в редактируемый (корректирует URL фрагмент).
    void make_editable();

    const std::filesystem::path& install_path() const;
    std::string url_string() const;

    /// Разобрать `DisplaySafeUrl` в `ParsedUrl`.
    static std::variant<ParsedUrl, ParsedUrlError> try_from(const DisplaySafeUrl& url);
    static ParsedUrl parse(const DisplaySafeUrl& url);

    bool operator==(const ParsedUrl&) const = default;
    std::strong_ordering operator<=>(const ParsedUrl& other) const {
        if (value_.index() != other.value_.index()) {
            return value_.index() <=> other.value_.index();
        }
        if (is_path()) return std::get<ParsedPathUrl>(value_) <=> std::get<ParsedPathUrl>(other.value_);
        if (is_directory()) return std::get<ParsedDirectoryUrl>(value_) <=> std::get<ParsedDirectoryUrl>(other.value_);
        if (is_git()) return std::get<ParsedGitUrl>(value_) <=> std::get<ParsedGitUrl>(other.value_);
        return std::get<ParsedArchiveUrl>(value_) <=> std::get<ParsedArchiveUrl>(other.value_);
    }

private:
    Variant value_;
};

// ============================================================================
// VerbatimParsedUrl
// ============================================================================

/// Сочетание разобранного `ParsedUrl` и исходного (verbatim) URL.
class VerbatimParsedUrl {
public:
    ParsedUrl parsed_url;
    DisplaySafeUrl verbatim;
    std::string given; // опциональная исходная строка пользователя

    VerbatimParsedUrl() = default;
    VerbatimParsedUrl(ParsedUrl parsed, DisplaySafeUrl raw, std::string given_str = {})
        : parsed_url(std::move(parsed)),
          verbatim(std::move(raw)),
          given(std::move(given_str)) {}

    static std::variant<VerbatimParsedUrl, ParsedUrlError> try_parse(
        std::string_view url_str,
        const std::optional<std::filesystem::path>& working_dir = std::nullopt);

    static VerbatimParsedUrl parse(std::string_view url_str,
                                   const std::optional<std::filesystem::path>& working_dir = std::nullopt);

    bool is_editable() const { return parsed_url.is_editable(); }
    void make_editable() { parsed_url.make_editable(); }

    std::string to_string() const { return std::string(verbatim.as_str()); }

    /// Ключ кеша (по verbatim URL).
    std::string cache_key() const { return std::string(verbatim.as_str()); }

    bool operator==(const VerbatimParsedUrl& other) const {
        return parsed_url == other.parsed_url && verbatim.as_str() == other.verbatim.as_str();
    }
    std::strong_ordering operator<=>(const VerbatimParsedUrl& other) const {
        if (auto c = verbatim.as_str() <=> other.verbatim.as_str(); c != 0) return c;
        return parsed_url <=> other.parsed_url;
    }
};

} // namespace yv::pypi

namespace std {
template <>
struct hash<yv::pypi::ParsedUrl> {
    size_t operator()(const yv::pypi::ParsedUrl& u) const noexcept {
        return std::hash<std::string>{}(u.url_string());
    }
};

template <>
struct hash<yv::pypi::VerbatimParsedUrl> {
    size_t operator()(const yv::pypi::VerbatimParsedUrl& u) const noexcept {
        return std::hash<std::string>{}(u.cache_key());
    }
};
} // namespace std
