#pragma once
#include <string>
#include <vector>
#include <string_view>
namespace yv::globfilter {
bool matches(std::string_view pattern, std::string_view text);
std::vector<std::string> filter(const std::vector<std::string>& patterns, const std::vector<std::string>& texts);
bool is_glob(std::string_view s);
}