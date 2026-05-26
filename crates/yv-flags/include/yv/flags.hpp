#pragma once
#include <atomic>
#include <cstdint>

namespace yv {

/// Bitflags for environment-level configuration.
enum class EnvironmentFlags : uint32_t {
    NONE                      = 0,
    SKIP_WHEEL_FILENAME_CHECK = 1 << 0,
    HIDE_BUILD_OUTPUT         = 1 << 1,
};

inline EnvironmentFlags operator|(EnvironmentFlags a, EnvironmentFlags b) {
    return static_cast<EnvironmentFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}
inline EnvironmentFlags operator&(EnvironmentFlags a, EnvironmentFlags b) {
    return static_cast<EnvironmentFlags>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}
inline bool has_flag(EnvironmentFlags f, EnvironmentFlags test) {
    return (static_cast<uint32_t>(f) & static_cast<uint32_t>(test)) != 0;
}

/// Initialize the environment flags. Returns false if already initialized.
bool init(EnvironmentFlags flags);

/// Check if a specific environment flag is set.
bool contains(EnvironmentFlags flag);

} // namespace yv
