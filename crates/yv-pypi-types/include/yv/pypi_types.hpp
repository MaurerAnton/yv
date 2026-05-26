#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <chrono>
#include "yv/pep440.hpp"

namespace yv::pypi {

/// Simple API response (PEP 503 simple index)
struct SimpleIndexEntry {
    std::string package_name;
    std::string url;
    std::string hash_sha256;
    std::string requires_python;
    std::string dist_info_metadata;
    bool yanked{false};
};

/// JSON API response for a package version
struct PackageMetadata {
    std::string name;
    std::string version;
    std::string summary;
    std::string description;
    std::string author;
    std::string license;
    std::vector<std::string> requires_dist;
    std::vector<std::string> requires_python;
    std::vector<std::string> classifiers;
    std::vector<std::string> project_urls;
};

/// File info from JSON API
struct PyPIFile {
    std::string filename;
    std::string url;
    std::string sha256;
    std::string md5;
    uint64_t size{0};
    std::string python_version;
    std::string packagetype;  // "sdist" or "bdist_wheel"
    std::chrono::system_clock::time_point upload_time;
    bool yanked{false};
};

/// Categorized files from a package version
struct PackageFiles {
    std::vector<PyPIFile> wheels;
    std::vector<PyPIFile> sdists;

    bool empty() const { return wheels.empty() && sdists.empty(); }
};

} // namespace yv::pypi
