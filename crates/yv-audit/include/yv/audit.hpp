#pragma once
#include <string>
#include <vector>
#include <optional>
namespace yv::audit {
struct Vulnerability { std::string id,package,version,description,fix_version; };
std::vector<Vulnerability> check(const std::string& requirements_file);
std::vector<Vulnerability> check_package(const std::string& name, const std::string& version);
}