#pragma once

#include <string>
#include <string_view>
#include <optional>
#include <vector>
#include <utility>
#include <stdexcept>
#include <algorithm>
#include <cstdint>
#include <ostream>

namespace yv {

/// Error type for DisplaySafeUrl parsing.
enum class DisplaySafeUrlErrorKind {
    ParseError,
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

/// A URL wrapper that redacts credentials and sensitive query parameters when displayed.
///
/// Usage:
///   auto url = DisplaySafeUrl::parse("https://user:pass@host.com/path?X-Amz-Signature=sig");
///   std::cout << url;  // prints "https://user:****@host.com/path?X-Amz-Signature=****"
class DisplaySafeUrl {
public:
    /// Parse a URL string, validating and rejecting ambiguous credentials.
    static DisplaySafeUrl parse(std::string_view input);

    /// Create from an already-validated URL string (no ambiguity checks).
    static DisplaySafeUrl from_raw(std::string raw) { return DisplaySafeUrl(std::move(raw)); }

    /// Get the original (unredacted) URL string.
    std::string_view raw() const noexcept { return raw_; }

    /// Get the scheme.
    std::string scheme() const;

    /// Get the host.
    std::string host() const;

    /// Get the username, if any.
    std::optional<std::string> username() const;

    /// Get the password, if any.
    std::optional<std::string> password() const;

    /// Get the port, if any.
    std::optional<uint16_t> port() const;

    /// Get the path.
    std::string path() const;

    /// Get the query string (raw, unredacted).
    std::optional<std::string> query() const;

    /// Get the fragment.
    std::optional<std::string> fragment() const;

    /// Join a relative path onto this URL. Returns a new DisplaySafeUrl.
    DisplaySafeUrl join(std::string_view input) const;

    /// Remove credentials from this URL.
    void remove_credentials();

    /// Return the URL with credentials removed (new copy).
    DisplaySafeUrl without_credentials() const;

    /// Get the redacted display string.
    std::string to_redacted_string() const;

    /// Get the unredacted display string (with credentials visible).
    std::string to_raw_string() const { return raw_; }

    /// Stream output uses redacted form.
    friend std::ostream& operator<<(std::ostream& os, const DisplaySafeUrl& url) {
        os << url.to_redacted_string();
        return os;
    }

    /// Comparison operators.
    bool operator==(const DisplaySafeUrl& other) const { return raw_ == other.raw_; }
    bool operator!=(const DisplaySafeUrl& other) const { return raw_ != other.raw_; }

private:
    explicit DisplaySafeUrl(std::string raw) : raw_(std::move(raw)) {}

    std::string raw_;

    // Parsed components (lazily parsed)
    struct Components;

    /// Build a raw URL string with redacted password and sensitive query params.
    std::string build_redacted() const;
};

/// Check if a path or fragment contains a credential-like pattern (`:` followed by `@`,
/// but skipping colons followed by `//` which indicate URL schemes).
bool has_credential_like_pattern(std::string_view s);

} // namespace yv

// std::hash
template <>
struct std::hash<yv::DisplaySafeUrl> {
    std::size_t operator()(const yv::DisplaySafeUrl& url) const noexcept {
        return std::hash<std::string_view>{}(url.raw());
    }
};
