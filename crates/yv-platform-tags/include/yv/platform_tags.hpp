#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <algorithm>

namespace yv {

/// Platform compatibility tags (as defined in PEP 425 and PEP 600)
class PlatformTags {
public:
    /// Get the tags for the current platform
    static std::vector<std::string> current();

    /// Check if a wheel filename is compatible with given tags
    static bool compatible(const std::string& wheel_filename, const std::vector<std::string>& tags);

    /// Parse tags from a wheel filename (name-ver-py_tag-abi_tag-platform_tag.whl)
    static std::vector<std::string> from_filename(const std::string& filename);

    /// Get the Python version tag for the current interpreter
    static std::string python_tag();

    /// Get the ABI tag for the current interpreter
    static std::string abi_tag();

    /// Get common manylinux tags
    static std::vector<std::string> manylinux_tags();

    /// Get macOS version tags
    static std::vector<std::string> macos_tags();

    /// Get Windows tags
    static std::vector<std::string> windows_tags();

    /// Check if a tag is a "none-any" universal tag
    static bool is_universal(const std::string& tag);
};

} // namespace yv
