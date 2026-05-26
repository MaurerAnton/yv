#pragma once
#include <string>
#include <filesystem>
namespace yv::trampoline_builder {
bool build_launcher(const std::filesystem::path& output, const std::string& python_path);
}