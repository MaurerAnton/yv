#pragma once
#include <string>
#include <string_view>
#include <algorithm>
#include <cctype>

namespace yv {

/// PEP 503 package name normalization
class PackageName {
public:
    PackageName() = default;
    explicit PackageName(std::string raw) : raw_(std::move(raw)), normalized_(normalize(raw_)) {}

    const std::string& raw() const { return raw_; }
    const std::string& normalized() const { return normalized_; }

    auto operator<=>(const PackageName& o) const { return normalized_ <=> o.normalized_; }
    bool operator==(const PackageName& o) const = default;

    struct Hash {
        size_t operator()(const PackageName& n) const {
            return std::hash<std::string>{}(n.normalized_);
        }
    };

    static std::string normalize(std::string_view name) {
        std::string r;
        for (char c : name) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (c == '_' || c == '.' || c == '-') r += '-';
            else r += c;
        }
        // Collapse consecutive hyphens
        std::string result;
        bool last_hyphen = false;
        for (char c : r) {
            if (c == '-') {
                if (!last_hyphen) result += c;
                last_hyphen = true;
            } else {
                result += c;
                last_hyphen = false;
            }
        }
        return result;
    }

private:
    std::string raw_;
    std::string normalized_;
};

/// Extra name normalization
using ExtraName = PackageName;

/// Group name normalization
using GroupName = PackageName;

} // namespace yv
