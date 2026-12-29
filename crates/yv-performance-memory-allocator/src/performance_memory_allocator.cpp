#include "yv/performance_memory_allocator.hpp"

#include <fstream>
#include <sstream>

namespace yv::allocator {

namespace {

bool parse_kb_field(const std::string& line, const std::string& prefix, std::size_t& out) {
    if (line.rfind(prefix, 0) != 0) {
        return false;
    }
    std::istringstream iss(line.substr(prefix.size()));
    std::size_t kb = 0;
    if (iss >> kb) {
        out = kb * 1024;
        return true;
    }
    return false;
}

} // anonymous namespace

AllocatorStats get_allocator_stats() {
    AllocatorStats stats;
#ifdef __linux__
    std::ifstream status("/proc/self/status");
    if (status) {
        std::string line;
        while (std::getline(status, line)) {
            if (parse_kb_field(line, "VmRSS:", stats.resident_bytes) ||
                parse_kb_field(line, "VmData:", stats.allocated_bytes) ||
                parse_kb_field(line, "VmSize:", stats.mapped_bytes)) {
                stats.available = true;
            }
        }
    }
#endif
    return stats;
}

void init_allocator() {
    // Сброс счётчиков профилирования при инициализации аллокатора.
    TrackingMetrics::reset();
}

} // namespace yv::allocator
