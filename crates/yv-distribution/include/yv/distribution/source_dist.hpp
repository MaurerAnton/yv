#pragma once

// yv-distribution/source_dist.hpp: построение исходных дистрибутивов (sdist / локальных /
// URL / Git), проверка свежести CacheInfo, разбор [build-system] из pyproject.toml
// и быстрый путь статических метаданных PEP 517.
// Пространство имён: yv::dist

#include "yv/distribution/error.hpp"
#include "yv/build_backend.hpp"
#include "yv/cache.hpp"
#include "yv/cache_info.hpp"
#include "yv/client/registry_client.hpp"
#include "yv/distribution_types.hpp"
#include "yv/git.hpp"
#include "yv/pypi_types.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::dist {

// ============================================================
// BuildSystemSpec — разобранная секция [build-system] из pyproject.toml
// ============================================================

struct BuildSystemSpec {
    std::vector<yv::Requirement> requires_;
    std::vector<std::string> requires_raw;
    std::string build_backend{"setuptools.build_meta:__legacy__"};
    std::optional<std::string> backend_path;
    bool explicit_section{false};
    bool has_pyproject_toml{false};

    /// Проверить, указывает ли бэкенд на нативный C++ бэкенд yv/uv.
    bool is_native_backend() const noexcept;

    /// Разобрать секцию [build-system] из текста pyproject.toml.
    static std::variant<BuildSystemSpec, std::string> parse_pyproject(std::string_view content);

    /// Прочитать pyproject.toml из каталога проекта (отсутствие файла -> legacy defaults).
    static BuildSystemSpec from_source_dir(const std::filesystem::path& source_dir);

    bool operator==(const BuildSystemSpec&) const = default;
};

// ============================================================
// StaticMetadataResult — результат статического чтения метаданных
// ============================================================

struct StaticMetadataResult {
    yv::pypi::CoreMetadata core;
    yv::pypi::ResolutionMetadata resolution;
    bool from_pkg_info{false};
    bool has_dynamic_deps{false};
};

// ============================================================
// PreparedSourceTree — подготовленное дерево исходников для сборки
// ============================================================

struct PreparedSourceTree {
    /// Локальный корень исходников (распакованный sdist / директория / git checkout).
    std::filesystem::path root;
    /// Временный каталог, который нужно удалить после завершения сборки (если создан).
    std::optional<yv::fs_util::TempDir> temp_dir;
    /// Сведения о [build-system].
    BuildSystemSpec build_system;
    /// Актуальный CacheInfo дерева исходников (для локальных/каталогов/архивов).
    std::optional<yv::cache_info::CacheInfo> cache_info;
    /// Имя исходного дистрибутива (если известно).
    std::string dist_name;
};

// ============================================================
// SourceDistBuilder — загрузка/распаковка исходников и чтение [build-system]
// ============================================================

class SourceDistBuilder {
public:
    SourceDistBuilder(yv::client::RegistryClient& client, yv::cache::Cache& cache);

    /// Опциональная настройка Git-транспорта.
    void set_git_http_settings(yv::git::GitHttpSettings settings) {
        git_settings_ = std::move(settings);
    }

    /// Проверить, устарел ли кэш исходного дистрибутива по CacheInfo.
    /// Возвращает true, если кэшированная запись актуальна.
    static bool is_cache_info_fresh(const std::optional<yv::cache_info::CacheInfo>& cached,
                                    const yv::cache_info::CacheInfo& current);

    /// Вычислить CacheInfo для локального файла или каталога (с учётом tool.yv/uv cache-keys).
    static std::optional<yv::cache_info::CacheInfo> compute_path_cache_info(
        const std::filesystem::path& path,
        std::string_view pyproject_toml = {});

    /// Разобрать pyproject.toml в каталоге и вернуть BuildSystemSpec.
    static BuildSystemSpec inspect_build_system(const std::filesystem::path& source_dir);

    /// Попытка быстрого статического чтения метаданных (PEP 517 / PEP 621 / PKG-INFO)
    /// без запуска бэкенда сборки, когда нет динамических зависимостей.
    static std::optional<StaticMetadataResult> try_static_metadata(
        const std::filesystem::path& source_dir);

    /// Прочитать статические метаданные из строки текста (PKG-INFO / pyproject.toml).
    static std::optional<StaticMetadataResult> try_static_metadata_from_text(
        std::string_view pkg_info_or_pyproject, bool is_pkg_info);

    /// Подготовить дерево исходников для дистрибутива (скачать/распаковать/Git checkout).
    /// Для локальных каталогов возвращает путь без копирования; для архивов/URL/Git
    /// извлекает в подкаталог cache.build_dir() и возвращает PreparedSourceTree.
    std::variant<PreparedSourceTree, DistError> prepare_source_tree(
        const SourceDist& sdist,
        HashPolicy hash_policy);

    /// Найти уже распакованный sdist в кэше, если CacheInfo свеж.
    std::optional<std::filesystem::path> find_cached_unpacked(const SourceDist& sdist);

    /// Путь ссылки в кэше для распакованного sdist.
    std::filesystem::path cache_link_path(const SourceDist& sdist) const;

    /// Извлечь архив sdist в `dest_dir` (с поддержкой strip-компонента верхнего каталога).
    static bool extract_sdist_archive(const std::filesystem::path& archive,
                                      const std::filesystem::path& dest_dir);

private:
    yv::client::RegistryClient& client_;
    yv::cache::Cache& cache_;
    yv::git::GitHttpSettings git_settings_;
    yv::git::GitResolver git_resolver_;
};

} // namespace yv::dist
