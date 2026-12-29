#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace yv::allocator {

/// Информация об используемом глобальном аллокаторе (системный / mimalloc / jemalloc).
constexpr const char* allocator_name() {
#if defined(_WIN32)
    return "system";
#elif defined(__GLIBC__)
    return "glibc/malloc";
#else
    return "system";
#endif
}

/// Статистика памяти процесса.
struct AllocatorStats {
    std::size_t allocated_bytes{0};
    std::size_t overhead_bytes{0};
    std::size_t resident_bytes{0};
    std::size_t mapped_bytes{0};
    bool available{false};
};

/// Потокобезопасный счётчик выделенных/освобождённых байт (хук для профилирования).
class TrackingMetrics {
public:
    static void record_alloc(std::size_t bytes) noexcept {
        allocated_.fetch_add(bytes, std::memory_order_relaxed);
        alloc_count_.fetch_add(1, std::memory_order_relaxed);
    }

    static void record_dealloc(std::size_t bytes) noexcept {
        deallocated_.fetch_add(bytes, std::memory_order_relaxed);
        dealloc_count_.fetch_add(1, std::memory_order_relaxed);
    }

    static void reset() noexcept {
        allocated_.store(0, std::memory_order_relaxed);
        deallocated_.store(0, std::memory_order_relaxed);
        alloc_count_.store(0, std::memory_order_relaxed);
        dealloc_count_.store(0, std::memory_order_relaxed);
    }

    static std::size_t current_allocated_bytes() noexcept {
        return allocated_.load(std::memory_order_relaxed);
    }

    static std::size_t total_allocated_bytes() noexcept {
        return allocated_.load(std::memory_order_relaxed);
    }

    static std::size_t total_deallocated_bytes() noexcept {
        return deallocated_.load(std::memory_order_relaxed);
    }

    static std::size_t alloc_count() noexcept {
        return alloc_count_.load(std::memory_order_relaxed);
    }

    static std::size_t dealloc_count() noexcept {
        return dealloc_count_.load(std::memory_order_relaxed);
    }

    static std::size_t live_bytes() noexcept {
        auto a = allocated_.load(std::memory_order_relaxed);
        auto d = deallocated_.load(std::memory_order_relaxed);
        return a >= d ? (a - d) : 0;
    }

private:
    inline static std::atomic<std::size_t> allocated_{0};
    inline static std::atomic<std::size_t> deallocated_{0};
    inline static std::atomic<std::size_t> alloc_count_{0};
    inline static std::atomic<std::size_t> dealloc_count_{0};
};

/// Получить статистику памяти процесса из /proc/self/status (Linux) или вернуть базовые значения.
AllocatorStats get_allocator_stats();

/// Инициализировать хук аллокатора (настройка параметров по умолчанию).
void init_allocator();

} // namespace yv::allocator
