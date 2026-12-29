#pragma once

// yv-distribution/error.hpp: типы ошибок дистрибутивов (DistErrorKind, DistError).

#include <cstdint>
#include <stdexcept>
#include <string>

namespace yv::dist {

enum class DistErrorKind : std::uint8_t {
    NotFound,
    NetworkError,
    HashMismatch,
    BuildError,
    UnsupportedPlatform,
    CacheError,
    InvalidMetadata,
};

class DistError : public std::runtime_error {
public:
    DistError(DistErrorKind kind, const std::string& msg)
        : std::runtime_error(msg), kind_(kind) {}

    DistErrorKind kind() const noexcept { return kind_; }

private:
    DistErrorKind kind_;
};

} // namespace yv::dist
