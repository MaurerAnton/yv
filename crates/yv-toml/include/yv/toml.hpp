#pragma once
#include <string>
#include <string_view>
#include <toml.hpp>

namespace yv::toml {

/// Parse a TOML document from a string.
///
/// Wraps toml11's toml::parse_str, returning a toml::value.
/// Throws toml::syntax_error on invalid TOML.
inline ::toml::value parse(std::string_view source) {
    return ::toml::parse_str(std::string(source));
}

/// Serialize a toml::value back to a TOML string.
///
/// Wraps toml11's toml::format.
inline std::string serialize(const ::toml::value& v) {
    return ::toml::format(v);
}

} // namespace yv::toml
