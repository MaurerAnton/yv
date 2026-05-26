#pragma once
#include <string>
#include <string_view>
#include <functional>
#include <compare>

namespace yv {

/// An optimized immutable identifier string.
/// Wraps a std::string with small-string optimization (SSO) from the standard library.
class SmallString {
public:
    SmallString() = default;
    SmallString(std::string s) : data_(std::move(s)) {}
    SmallString(std::string_view s) : data_(s) {}
    SmallString(const char* s) : data_(s) {}

    // Accessors
    const std::string& str() const { return data_; }
    const char* c_str() const { return data_.c_str(); }
    size_t size() const { return data_.size(); }
    bool empty() const { return data_.empty(); }

    operator std::string_view() const { return data_; }

    // Comparison
    auto operator<=>(const SmallString& other) const = default;
    bool operator==(const SmallString& other) const = default;

    // Hash
    friend struct std::hash<SmallString>;

private:
    std::string data_;
};

} // namespace yv

namespace std {
template<>
struct hash<yv::SmallString> {
    size_t operator()(const yv::SmallString& s) const noexcept {
        return std::hash<std::string>{}(s.data_);
    }
};
} // namespace std
