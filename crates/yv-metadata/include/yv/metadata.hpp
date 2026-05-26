#pragma once
#include <string>
#include <vector>
#include <optional>
namespace yv::metadata {
struct PackageMetadata { std::string name,version,summary,author,license,home_page; std::vector<std::string> requires_dist,classifiers; };
std::optional<PackageMetadata> from_dist_info(const std::string& path);
std::optional<PackageMetadata> from_wheel(const std::string& wheel_path);
}