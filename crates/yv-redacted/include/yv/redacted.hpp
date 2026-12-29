#pragma once

#include <algorithm>
#include <compare>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv {

/// Error categories for URL parsing and validation.
enum class DisplaySafeUrlErrorKind {
    ParseError,
    RelativeUrlWithoutBase,
    EmptyHost,
    InvalidPort,
    InvalidIpv4Address,
    InvalidIpv6Address,
    RelativeUrlWithCannotBeABaseBase,
    SetHostOnCannotBeABaseUrl,
    AmbiguousAuthority,
};

class DisplaySafeUrlError : public std::runtime_error {
public:
    explicit DisplaySafeUrlError(const std::string& msg, DisplaySafeUrlErrorKind kind)
        : std::runtime_error(msg), kind_(kind) {}

    DisplaySafeUrlErrorKind kind() const noexcept { return kind_; }

private:
    DisplaySafeUrlErrorKind kind_;
};

/// URL wrapper with RFC 3986 / WHATWG handling and credential/query redaction on display.
///
/// The complete parsed URL, including credentials, remains available in memory.
/// Display and stream formatting redact credentials and recognized sensitive query parameters.
class DisplaySafeUrl {
public:
    /// Parsed URL components used internally.
    struct Parts {
        std::string scheme;
        bool has_authority = false;
        bool cannot_be_a_base = false;
        std::optional<std::string> username;
        std::optional<std::string> password; // has_value() means ':' was present
        std::optional<std::string> host;     // nullopt if no host (e.g. file:///path)
        std::optional<uint16_t> port;        // explicit non-default port
        std::string path;                    // hierarchical path or opaque path
        std::optional<std::string> query;    // has_value() means '?' was present
        std::optional<std::string> fragment; // has_value() means '#' was present

        bool operator==(const Parts&) const = default;
        std::strong_ordering operator<=>(const Parts&) const = default;
    };

    /// Конструктор по умолчанию (пустой URL).
    DisplaySafeUrl() = default;

    /// Parse a URL string, validating and rejecting ambiguous credentials.
    static DisplaySafeUrl parse(std::string_view input);

    /// Parse a URL string without the ambiguous-credential check.
    static DisplaySafeUrl parse_relaxed(std::string_view input);

    /// Create from an already-validated URL string (no ambiguity checks).
    static DisplaySafeUrl from_raw(std::string raw);

    /// Construct a file URL from an absolute filesystem path.
    static std::optional<DisplaySafeUrl> from_file_path(const std::filesystem::path& path);

    /// Construct a directory file URL (with trailing slash) from an absolute path.
    static std::optional<DisplaySafeUrl> from_directory_path(const std::filesystem::path& path);

    /// Get the original (unredacted) normalized URL string.
    std::string_view raw() const noexcept { return raw_; }
    std::string_view as_str() const noexcept { return raw_; }

    /// Get the scheme (without trailing colon, lowercased).
    std::string scheme() const;

    /// Получить невладеющий срез схемы (без аллокаций, валиден пока жив DisplaySafeUrl).
    std::string_view scheme_view() const noexcept { return parts_.scheme; }

    /// Get the authority (userinfo@host:port), including credentials and port.
    std::string authority() const;

    /// Get the host string (empty if none).
    std::string host() const;

    /// Получить невладеющий срез хоста (валиден пока жив DisplaySafeUrl).
    std::optional<std::string_view> host_view() const noexcept {
        if (parts_.host.has_value() && !parts_.host->empty()) {
            return std::string_view(*parts_.host);
        }
        return std::nullopt;
    }

    /// Get the host as an optional string (nullopt for file URLs with empty host or opaque URLs).
    std::optional<std::string> host_str() const;

    /// Return whether the URL has a host.
    bool has_host() const;

    /// Return whether the URL has an authority section (`//...`).
    bool has_authority() const;

    /// Return whether the URL has an opaque path.
    bool cannot_be_a_base() const;

    /// Get the username, if any (nullopt if no userinfo; may be empty string for `:pass@`).
    std::optional<std::string> username() const;

    /// Get the password, if any (engaged if `:` was present, even if empty).
    std::optional<std::string> password() const;

    /// Get the explicit non-default port, if any.
    std::optional<uint16_t> port() const;

    /// Return the known default port for this scheme, if any.
    static std::optional<uint16_t> default_port_for_scheme(std::string_view scheme);

    /// Return the scheme's default port, if known.
    std::optional<uint16_t> default_port() const;

    /// Return the explicit port or the scheme's known default.
    std::optional<uint16_t> port_or_known_default() const;

    /// Get the percent-encoded path.
    std::string path() const;

    /// Return percent-encoded path segments, unless the URL has an opaque path.
    std::optional<std::vector<std::string>> path_segments() const;

    /// Get the query string (raw, unredacted), if present.
    std::optional<std::string> query() const;

    /// Return decoded form-urlencoded query pairs.
    std::vector<std::pair<std::string, std::string>> query_pairs() const;

    /// Get the fragment (without leading '#'), if present.
    std::optional<std::string> fragment() const;

    /// Return whether this URL carries user credentials.
    bool has_credentials() const;

    /// Scheme helpers.
    bool is_file() const;
    bool is_http() const;
    bool is_https() const;

    /// Set or clear fragment.
    void set_fragment(std::optional<std::string_view> fragment);

    /// Set or clear query.
    void set_query(std::optional<std::string_view> query);

    /// Set path (percent-encoding as needed).
    void set_path(std::string_view path);

    /// Set username (returns false if URL does not support credentials).
    bool set_username(std::string_view username);

    /// Set or clear password (returns false if URL does not support credentials).
    bool set_password(std::optional<std::string_view> password);

    /// Path segment editing helpers.
    void clear_path_segments();
    void pop_if_empty_path_segment();
    void pop_path_segment();
    void push_path_segment(std::string_view segment);

    /// Append query parameter using application/x-www-form-urlencoded encoding.
    void append_query_pair(std::string_view name, std::string_view value);

    /// Join a relative reference onto this URL. Returns a new DisplaySafeUrl.
    DisplaySafeUrl join(std::string_view input) const;

    /// Remove credentials from this URL (preserving ssh `git` username convention).
    void remove_credentials();

    /// Return the URL with credentials removed (new copy).
    DisplaySafeUrl without_credentials() const;

    /// Convert a file URL to a filesystem path.
    std::optional<std::filesystem::path> to_file_path() const;

    /// Get the redacted display string.
    std::string to_redacted_string() const;

    /// Alias for to_redacted_string().
    std::string redacted() const { return to_redacted_string(); }

    /// Get the unredacted URL string (with credentials visible).
    std::string to_raw_string() const { return raw_; }

    /// Return display string without masking credentials.
    std::string displayable_with_credentials() const { return raw_; }

    /// Replace occurrences of this URL in a message with its redacted form.
    std::string redact_in(std::string_view message) const;

    /// Stream output uses redacted form.
    friend std::ostream& operator<<(std::ostream& os, const DisplaySafeUrl& url) {
        os << url.to_redacted_string();
        return os;
    }

    /// Comparison operators (lexicographic over normalized URL string).
    bool operator==(const DisplaySafeUrl& other) const = default;
    std::strong_ordering operator<=>(const DisplaySafeUrl& other) const = default;

private:
    explicit DisplaySafeUrl(std::string raw);

    static DisplaySafeUrl parse_internal(std::string_view input, bool reject_ambiguous);

    void rebuild_from(const Parts& parts);
    static std::string serialize(const Parts& parts);
    static Parts parse_parts(std::string_view input);

    std::string raw_;
    Parts parts_;
};

/// Check if a path or fragment contains a credential-like pattern (`:` followed by `@`,
/// but skipping colons followed by `//` which indicate URL schemes).
bool has_credential_like_pattern(std::string_view s);

/// Errors that can be thrown by URL operations.
inline std::string to_string(const DisplaySafeUrl& url) {
    return url.to_redacted_string();
}

} // namespace yv

// std::hash specialization based on normalized raw URL.
template <>
struct std::hash<yv::DisplaySafeUrl> {
    std::size_t operator()(const yv::DisplaySafeUrl& url) const noexcept {
        return std::hash<std::string_view>{}(url.as_str());
    }
};
