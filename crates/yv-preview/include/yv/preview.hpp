#pragma once
#include <atomic>
namespace yv::preview {
extern std::atomic<bool> is_enabled;
void enable(); void disable(); bool enabled();
}