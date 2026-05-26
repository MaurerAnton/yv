#pragma once
#include <string>
#include <vector>
#include <filesystem>
namespace yv::bin_install {
bool install_bin(const std::string& package, const std::string& venv_path);
bool uninstall_bin(const std::string& package, const std::string& venv_path);
std::vector<std::string> list_bins(const std::string& venv_path);
std::filesystem::path bin_dir(const std::string& venv_path);
}