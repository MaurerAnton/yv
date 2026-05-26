#pragma once
#include <string>
#include <string_view>
#include <filesystem>
#include <optional>
namespace yv::build {
struct BuildResult { bool success; std::string wheel_path; std::string sdist_path; std::string error; };
BuildResult build_package(const std::filesystem::path& source_dir, const std::filesystem::path& output_dir);
BuildResult build_wheel(const std::filesystem::path& source_dir, const std::filesystem::path& output_dir);
BuildResult build_sdist(const std::filesystem::path& source_dir, const std::filesystem::path& output_dir);
}