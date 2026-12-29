#pragma once

// yv-pypi-types: зонтичный заголовок порта uv-pypi-types 0.14.0
// Пространство имён: yv::pypi

#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/pypi_types/hash.hpp"
#include "yv/pypi_types/metadata.hpp"
#include "yv/pypi_types/simple_json.hpp"
#include "yv/pypi_types/direct_url.hpp"
#include "yv/pypi_types/parsed_url.hpp"
#include "yv/pypi_types/conflicts.hpp"

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace yv::pypi {

/// Простая запись PEP 503 для обратной совместимости с существующими вызовами.
struct SimpleIndexEntry {
    std::string package_name;
    std::string url;
    std::string hash_sha256;
    std::string requires_python;
    std::string dist_info_metadata;
    bool yanked{false};
};

/// Метаданные версии пакета (совместимый DTO).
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

/// Информация о файле в JSON API (совместимый DTO).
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

/// Сгруппированные файлы версии пакета (совместимый DTO).
struct PackageFiles {
    std::vector<PyPIFile> wheels;
    std::vector<PyPIFile> sdists;

    bool empty() const noexcept { return wheels.empty() && sdists.empty(); }
};

} // namespace yv::pypi
