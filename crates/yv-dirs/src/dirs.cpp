#include "yv/dirs.hpp"
#include <cstdlib>
namespace yv::dirs {
std::filesystem::path home(){const char*h=std::getenv("HOME");return h?h:".";}
std::filesystem::path cache(){const char*x=std::getenv("XDG_CACHE_HOME");if(x)return std::filesystem::path(x)/"yv";return home()/".cache/yv";}
std::filesystem::path config(){const char*x=std::getenv("XDG_CONFIG_HOME");if(x)return std::filesystem::path(x)/"yv";return home()/".config/yv";}
}