#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <variant>
#include <vector>

namespace yv::netrc {

/// Authentication credentials for a single host.
struct Authenticator {
    /// Identify a user on the remote machine.
    std::string login;

    /// Supply an additional account password.
    std::string account;

    /// Supply a password.
    std::string password;

    bool operator==(const Authenticator&) const = default;
};

/// Error type for netrc parsing failures.
class ParsingError : public std::runtime_error {
public:
    ParsingError(uint32_t lineno, std::string message)
        : std::runtime_error(
              "parsing error: " + message + " (line " + std::to_string(lineno) + ")")
        , lineno_(lineno)
        , message_(std::move(message)) {}

    uint32_t lineno() const { return lineno_; }
    const std::string& message() const { return message_; }

private:
    uint32_t lineno_;
    std::string message_;
};

/// Error type for netrc file operations.
class NetrcError : public std::runtime_error {
public:
    enum class Kind {
        Io,
        Parsing,
    };

    NetrcError(Kind kind, std::string msg, std::optional<ParsingError> parse_err = std::nullopt)
        : std::runtime_error(std::move(msg))
        , kind_(kind)
        , parse_err_(std::move(parse_err)) {}

    Kind kind() const { return kind_; }
    const std::optional<ParsingError>& parsing_error() const { return parse_err_; }

private:
    Kind kind_;
    std::optional<ParsingError> parse_err_;
};

/// Represents a parsed .netrc file.
///
/// Contains host authenticators and macro definitions.
class Netrc {
public:
    Netrc() = default;

    /// Dictionary mapping host names to their authenticators.
    std::unordered_map<std::string, Authenticator> hosts;

    /// Dictionary mapping macro names to their line lists.
    std::unordered_map<std::string, std::vector<std::string>> macros;

    /// Look up the NETRC environment variable, or use ~/.netrc, and parse.
    ///
    /// Returns the parsed Netrc on success.
    /// Throws NetrcError on failure.
    static Netrc from_env();

    /// Parse a netrc file from the given path.
    ///
    /// Returns the parsed Netrc on success.
    /// Throws NetrcError on I/O or parsing failure.
    static Netrc from_file(const std::filesystem::path& path);

    /// Parse netrc content from a string.
    ///
    /// Throws ParsingError on parse failure.
    static Netrc parse(std::string_view content);

    /// Find the authenticator for a given host.
    ///
    /// Returns nullptr if not found.
    const Authenticator* find(const std::string& host) const;

    /// Find the authenticator for a given host, or fall back to "default".
    const Authenticator* find_or_default(const std::string& host) const;

    /// Lookup an authenticator by host (returns optional copy).
    std::optional<Authenticator> lookup(const std::string& host) const {
        if (auto* p = find_or_default(host)) return *p;
        return std::nullopt;
    }

    /// Format netrc entries (parity with upstream Display impl).
    std::string to_string() const;

    friend std::ostream& operator<<(std::ostream& os, const Netrc& netrc) {
        return os << netrc.to_string();
    }

private:
    /// Determine the netrc file path from environment variables.
    static std::optional<std::filesystem::path> locate_file();
};

} // namespace yv::netrc
