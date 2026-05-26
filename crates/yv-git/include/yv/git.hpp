#pragma once
#include <string>
#include <filesystem>
#include <optional>
#include "yv/git_types.hpp"
namespace yv::git {
bool clone(const GitUrl& url, const std::filesystem::path& dest);
bool fetch(const std::filesystem::path& repo);
std::optional<std::string> current_revision(const std::filesystem::path& repo);
}