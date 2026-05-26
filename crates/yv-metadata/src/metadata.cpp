#include "yv/metadata.hpp"
#include <fstream>
#include <filesystem>
namespace yv::metadata {
std::optional<PackageMetadata> from_dist_info(const std::string& path){
    auto meta=std::filesystem::path(path)/"METADATA"; if(!std::filesystem::exists(meta))return std::nullopt;
    PackageMetadata pm; std::ifstream in(meta); std::string line;
    while(std::getline(in,line)){if(line.starts_with("Name:"))pm.name=line.substr(6);else if(line.starts_with("Version:"))pm.version=line.substr(9);else if(line.starts_with("Summary:"))pm.summary=line.substr(9);else if(line.starts_with("Author:"))pm.author=line.substr(8);else if(line.starts_with("License:"))pm.license=line.substr(9);else if(line.starts_with("Home-page:"))pm.home_page=line.substr(11);else if(line.starts_with("Requires-Dist:"))pm.requires_dist.push_back(line.substr(15));else if(line.starts_with("Classifier:"))pm.classifiers.push_back(line.substr(12));}
    return pm;
}
std::optional<PackageMetadata> from_wheel(const std::string&){return std::nullopt;}
}