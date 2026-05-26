#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <random>
#include <algorithm>
#include <optional>
#include <functional>
#include <ostream>

namespace yv {

/// A unique identifier: 16 characters drawn from a 64-character alphabet.
/// Provides 96 bits of entropy (16 chars × 6 bits/char).
class Id {
public:
    /// The 64-character alphabet used for ID generation.
    static constexpr std::string_view alphabet() {
        return "_-0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    }

    /// Generate an Id using std::random_device + std::mt19937 (cryptographically seeded).
    static Id generate();

    /// Parse an Id from a string. Returns std::nullopt if the string is invalid
    /// (wrong length or contains characters not in the alphabet).
    static std::optional<Id> from_string(std::string_view s);

    /// Construct an empty (all-underscore) Id.
    Id() noexcept : data_(init_empty()) {}

    /// String view of the ID.
    std::string_view str() const noexcept {
        return std::string_view(data_.data(), data_.size());
    }

    /// Conversion to std::string.
    std::string to_string() const {
        return std::string(data_.begin(), data_.end());
    }

    /// Implicit conversion to std::string.
    operator std::string() const {
        return to_string();
    }

    /// Raw char array access.
    const std::array<char, 16>& bytes() const noexcept { return data_; }

    /// Size: always 16.
    static constexpr std::size_t size() noexcept { return 16; }

    /// Comparison operators.
    auto operator<=>(const Id&) const = default;

private:
    static constexpr std::array<char, 16> init_empty() noexcept {
        std::array<char, 16> arr{};
        arr.fill('_');
        return arr;
    }

    /// Reduce 16 random bytes to 16 characters from the alphabet.
    static std::array<char, 16> reduce(const std::array<uint8_t, 16>& raw);

    explicit Id(std::array<char, 16> data) noexcept : data_(data) {}

    std::array<char, 16> data_;
};

/// Stream output.
inline std::ostream& operator<<(std::ostream& os, const Id& id) {
    os << id.str();
    return os;
}

} // namespace yv

// std::hash specialization for Id
template <>
struct std::hash<yv::Id> {
    std::size_t operator()(const yv::Id& id) const noexcept {
        return std::hash<std::string_view>{}(id.str());
    }
};
