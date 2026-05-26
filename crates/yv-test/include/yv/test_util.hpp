#pragma once
#include <string>
#include <filesystem>
namespace yv::test_util {
std::filesystem::path temp_dir();
bool create_test_package(const std::filesystem::path& dir, const std::string& name);
}