#pragma once
#include <string>
#include <vector>
#include <filesystem>
#include <optional>
namespace yv::extract {
enum class ArchiveFormat { Zip, TarGz, TarBz2, TarXz, TarZst, Tar };
ArchiveFormat detect(const std::string& path);
bool extract(const std::string& archive, const std::string& dest, ArchiveFormat fmt);
bool extract_archive(const std::string& archive, const std::string& dest);
std::vector<std::string> list_contents(const std::string& archive);
}