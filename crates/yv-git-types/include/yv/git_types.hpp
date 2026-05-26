#pragma once
#include <string>
#include <optional>
namespace yv::git {
struct GitUrl { std::string repository; std::optional<std::string> reference; std::optional<std::string> subdirectory; };
GitUrl parse_git_url(std::string_view url);
std::string to_string(const GitUrl& url);
}