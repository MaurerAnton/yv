#pragma once
#include <string>
#include <vector>
#include <filesystem>
namespace yv::tool {
struct ToolEntry { std::string name,package,version,entry_point,install_path; };
std::vector<ToolEntry> list_installed();
bool install(const std::string& package);
bool uninstall(const std::string& package);
std::filesystem::path tools_dir();
}