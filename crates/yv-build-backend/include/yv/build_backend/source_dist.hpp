#pragma once

// yv-build-backend: сборка source distribution (.tar.gz)
// Порт uv-build-backend::source_dist

#include "yv/build_backend/metadata.hpp"
#include "yv/build_backend/settings.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace yv::build_backend {

// ============================================================================
// SdistFileEntry
// ============================================================================

/// Запись о файле, подлежащем упаковке в sdist.
struct SdistFileEntry {
    /// Путь внутри архива с префиксом `<name>-<version>/`.
    std::string archive_path;
    /// Путь к файлу на диске.
    std::filesystem::path source_path;
    /// Есть ли бит исполнения.
    bool executable{false};
    /// Размер файла в байтах.
    std::uint64_t size_bytes{0};
};

// ============================================================================
// Обнаружение файлов sdist
// ============================================================================

/// Найти все файлы исходного дерева, которые должны попасть в sdist.
/// Включает `pyproject.toml`, `README*`, лицензии, исходный код и сопутствующие файлы,
/// прошедшие через `yv-globfilter` (`source-include` / `source-exclude` / `sdist-exclude`).
std::vector<SdistFileEntry> list_sdist_files(const std::filesystem::path& source_tree,
                                             const BuildBackendSettings& settings = {});

/// Найти файлы sdist с уже разобранными метаданными.
std::vector<SdistFileEntry> list_sdist_files(const std::filesystem::path& source_tree,
                                             const BuildBackendSettings& settings,
                                             const PyProjectMetadata& metadata);

// ============================================================================
// Сборка sdist (.tar.gz)
// ============================================================================

/// Собрать детерминированный `.tar.gz` в каталог `sdist_directory`.
/// Файлы упаковываются с префиксом `<normalized_name>-<version>/`, включает
/// `pyproject.toml`, `PKG-INFO`, README, license-файлы и исходники.
/// Возвращает имя созданного архива (например, `pkg-1.0.0.tar.gz`).
std::string build_sdist(const std::filesystem::path& source_tree,
                        const std::filesystem::path& sdist_directory,
                        const BuildBackendSettings& settings = {});

} // namespace yv::build_backend
