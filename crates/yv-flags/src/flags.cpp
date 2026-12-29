#include "yv/flags.hpp"
#include <atomic>

namespace yv {
namespace {

std::atomic<uint32_t> g_flags{0};
std::atomic<bool> g_initialized{false};

} // anonymous namespace

bool init(EnvironmentFlags flags) {
    bool expected = false;
    if (g_initialized.compare_exchange_strong(expected, true)) {
        g_flags.store(static_cast<uint32_t>(flags), std::memory_order_relaxed);
        return true;
    }
    return false;
}

bool contains(EnvironmentFlags flag) {
    if (!g_initialized.load(std::memory_order_relaxed)) {
        // Аналог uv-flags: до инициализации возвращается EnvironmentFlags::default() (0).
        return (0u & static_cast<uint32_t>(flag)) != 0;
    }
    uint32_t current = g_flags.load(std::memory_order_relaxed);
    return (current & static_cast<uint32_t>(flag)) != 0;
}

void reset_for_testing() {
    g_flags.store(0, std::memory_order_relaxed);
    g_initialized.store(false, std::memory_order_relaxed);
}

} // namespace yv
