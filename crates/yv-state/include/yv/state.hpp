#pragma once
#include <string>
#include <filesystem>
namespace yv::state {
std::filesystem::path state_dir();
std::filesystem::path cache_dir();
std::filesystem::path data_dir();
}