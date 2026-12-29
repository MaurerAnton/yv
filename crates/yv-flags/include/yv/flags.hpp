#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>

namespace yv {

/// Битфлаги конфигурации окружения (аналог uv-flags).
enum class EnvironmentFlags : uint32_t {
    NONE                      = 0,
    SKIP_WHEEL_FILENAME_CHECK = 1u << 0,
    HIDE_BUILD_OUTPUT         = 1u << 1,
};

inline EnvironmentFlags operator|(EnvironmentFlags a, EnvironmentFlags b) {
    return static_cast<EnvironmentFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}
inline EnvironmentFlags operator&(EnvironmentFlags a, EnvironmentFlags b) {
    return static_cast<EnvironmentFlags>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}
inline EnvironmentFlags& operator|=(EnvironmentFlags& a, EnvironmentFlags b) {
    a = a | b;
    return a;
}
inline EnvironmentFlags operator~(EnvironmentFlags a) {
    return static_cast<EnvironmentFlags>(~static_cast<uint32_t>(a));
}
inline bool has_flag(EnvironmentFlags f, EnvironmentFlags test) {
    return (static_cast<uint32_t>(f) & static_cast<uint32_t>(test)) != 0;
}

/// Оболочка-тип над EnvironmentFlags для совместимости с uv_flags::EnvironmentFlags.
using Flags = EnvironmentFlags;

/// Инициализировать флаги окружения. Возвращает false, если флаги уже были инициализированы.
bool init(EnvironmentFlags flags);

/// Проверить, установлен ли указанный флаг окружения.
bool contains(EnvironmentFlags flag);

/// Сбросить глобальное состояние флагов (для тестов).
void reset_for_testing();

} // namespace yv
