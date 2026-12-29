#pragma once

// yv-build: высокоуровневая обёртка сборки пакетов поверх чистого C++ yv-build-backend
// Без вызовов внешних оболочек и запуска подпроцессов

#include "yv/build_backend.hpp"

#include <filesystem>
#include <string>

namespace yv::build {

/// Результат сборки пакета (совместимость со старыми вызовами).
struct BuildResult {
    bool success{false};
    std::string wheel_path;
    std::string sdist_path;
    std::string error;
};

/// Собрать wheel и sdist в каталог `output_dir` через yv::build_backend.
BuildResult build_package(const std::filesystem::path& source_dir,
                          const std::filesystem::path& output_dir);

/// Собрать wheel в каталог `output_dir` через yv::build_backend.
BuildResult build_wheel(const std::filesystem::path& source_dir,
                        const std::filesystem::path& output_dir);

/// Собрать sdist (.tar.gz) в каталог `output_dir` через yv::build_backend.
BuildResult build_sdist(const std::filesystem::path& source_dir,
                        const std::filesystem::path& output_dir);

/// Собрать editable wheel (PEP 660) в каталог `output_dir`.
BuildResult build_editable(const std::filesystem::path& source_dir,
                           const std::filesystem::path& output_dir);

} // namespace yv::build
