#pragma once

// yv-distribution: зонтичный заголовок порта uv-distribution 0.14.0 (C++20).
// Экспортирует модульные подзаголовки:
//   - yv/distribution/source_dist.hpp       (SourceDistBuilder, BuildSystemSpec, статические метаданные)
//   - yv/distribution/registry_wheel.hpp    (BuiltWheelIndex, LocalWheel, распаковка в Archive)
//   - yv/distribution/database.hpp          (DistributionDatabase, BuildHooks, Batch Prefetch)
// и сохраняет полную обратную совместимость со старым API (DistributionDatabase, DistributionDownloader,
// PlatformTags, SourceDistResolver, BuildContext, DistError).

#include "yv/distribution/database.hpp"
#include "yv/distribution/registry_wheel.hpp"
#include "yv/distribution/source_dist.hpp"
#include "yv/distribution_types.hpp"
#include "yv/pep440.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace yv::dist {

// ============================================================
// DistributionDownloader — совместимый загрузчик/распаковщик дистрибутивов
// (без вызова командной оболочки, на базе yv::extract и yv::unix_util::run_subprocess)
// ============================================================

class DistributionDownloader {
public:
    DistributionDownloader() = default;

    /// Скачать прямые дистрибутивы в указанный каталог кэша (если передан URL).
    std::optional<std::string> download(const Dist& dist, const std::string& cache_dir);

    /// Собрать source distribution в wheel через BuildContext (без вызова shell).
    std::optional<std::string> build_wheel(const SourceDist& sdist,
                                           const std::string& output_dir,
                                           const BuildInfo& build_info);

    /// Распаковать wheel-архив в target_dir через yv::extract::extract_zip.
    std::optional<std::string> extract_wheel(const std::string& wheel_path,
                                             const std::string& target_dir);

private:
    std::string cache_dir_;
};

// ============================================================
// PlatformTags — совместимый фасад над yv::PlatformTags (yv-platform-tags)
// ============================================================

class PlatformTags {
public:
    PlatformTags() = default;

    /// Получить текущие платформенные теги хоста.
    static std::vector<std::string> current();

    /// Проверить совместимость filename wheel с набором платформенных тегов.
    static bool is_compatible(const std::string& wheel_filename,
                              const std::vector<std::string>& tags);

    /// Разобрать [python, abi, platform] теги из имени wheel-файла.
    static std::vector<std::string> parse_from_filename(const std::string& filename);
};

// ============================================================
// SourceDistResolver — определение расширения исходного дистрибутива
// ============================================================

class SourceDistResolver {
public:
    /// Определить расширение sdist по имени файла.
    static std::optional<SourceDistExtension> from_filename(const std::string& filename);

    /// Определить расширение sdist по URL (отбрасывая query/fragment).
    static std::optional<SourceDistExtension> from_url(const std::string& url);
};

// ============================================================
// BuildContext — контекст изолированной сборки (без вызова shell)
// ============================================================

class BuildContext {
public:
    BuildContext() = default;

    /// Подготовить временный каталог сборки и выходной каталог.
    bool setup(const std::string& source_dir, const std::string& output_dir);

    /// Запустить PEP 517 сборку через yv::virtualenv / python3 без шелл-интерполяции.
    bool run_build(const BuildInfo& info);

    /// Удалить временные артефакты сборки.
    void cleanup();

    const std::string& output_dir() const { return output_dir_; }

private:
    std::string temp_dir_;
    std::string output_dir_;
    std::string source_dir_;
};

// ============================================================
// Ошибки дистрибутивов
// ============================================================

enum class DistErrorKind : std::uint8_t {
    NotFound,
    NetworkError,
    HashMismatch,
    BuildError,
    UnsupportedPlatform,
    CacheError,
    InvalidMetadata,
};

class DistError : public std::runtime_error {
public:
    DistError(DistErrorKind kind, const std::string& msg)
        : std::runtime_error(msg), kind_(kind) {}

    DistErrorKind kind() const noexcept { return kind_; }

private:
    DistErrorKind kind_;
};

} // namespace yv::dist
