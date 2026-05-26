#include "yv/dispatch.hpp"
#include <filesystem>

namespace yv::dispatch {

bool BuildDispatch::setup(const std::string& source_dir, const std::string& wheel_dir) {
    source_dir_ = source_dir;
    wheel_dir_ = wheel_dir;
    temp_dir_ = wheel_dir + "/build-tmp";
    std::filesystem::create_directories(temp_dir_);
    std::filesystem::create_directories(wheel_dir_);
    return true;
}

bool BuildDispatch::build_wheel(const std::string&, const std::string&, const std::string&) {
    return false; // requires build frontend (pip/build module)
}

bool BuildDispatch::build_sdist(const std::string&, const std::string&) {
    return false; // requires build frontend
}

std::string BuildDispatch::build_env_path() const { return temp_dir_; }

} // namespace yv::dispatch
