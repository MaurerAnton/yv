#include "yv/version.hpp"

// Версия задаётся compile-time константой в заголовке "yv/version.hpp".
// Совместимость с upstream crates/uv-version (0.14.0) сохраняется.
namespace yv {

const char* version_info_str() {
    static const std::string info = VersionInfo::current().to_string();
    return info.c_str();
}

} // namespace yv
