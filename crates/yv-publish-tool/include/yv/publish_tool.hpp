#pragma once
#include <string>
#include <filesystem>
namespace yv::publish_tool {
bool publish(const std::filesystem::path& dist_dir, const std::string& repository, const std::string& token);
bool check_credentials(const std::string& repository);
}