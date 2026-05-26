#include "yv/state.hpp"
#include <cstdlib>
namespace yv::state {
std::filesystem::path state_dir(){const char*h=std::getenv("HOME");return h?std::filesystem::path(h)/".local/state/yv":std::filesystem::path("/tmp/yv-state");}
std::filesystem::path cache_dir(){const char*h=std::getenv("HOME");return h?std::filesystem::path(h)/".cache/yv":std::filesystem::path("/tmp/yv-cache");}
std::filesystem::path data_dir(){const char*h=std::getenv("HOME");return h?std::filesystem::path(h)/".local/share/yv":std::filesystem::path("/tmp/yv-data");}
}