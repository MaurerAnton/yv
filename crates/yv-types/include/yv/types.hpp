#pragma once

// yv-types: фундаментальные типы, разделяемые между крейтами yv.
// Порт uv-types 0.14.0 (builds, hash, downloads/InFlight, requirements, traits).
// Пространство имён: yv::types

#include "yv/cache.hpp"
#include "yv/configuration.hpp"
#include "yv/distribution_filename.hpp"
#include "yv/distribution_types.hpp"
#include "yv/errors.hpp"
#include "yv/git.hpp"
#include "yv/normalize.hpp"
#include "yv/once_map.hpp"
#include "yv/pep440.hpp"
#include "yv/pypi_types.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/redacted.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace yv::types {

// ============================================================================
// SourceTreeEditablePolicy (совместимость с ранним заглушечным типом)
// ============================================================================

struct SourceTreeEditablePolicy {
    bool editable{false};
    bool is_virtual{false};
    bool operator==(const SourceTreeEditablePolicy&) const = default;
};

// ============================================================================
// BuildIsolation — режим изоляции среды сборки (uv-types::builds::BuildIsolation)
// ============================================================================

struct BuildIsolation {
    enum class Kind : std::uint8_t {
        Isolated,
        Shared,
        SharedPackage,
    };
    using enum Kind;

    Kind kind{Isolated};
    std::vector<yv::PackageName> packages;

    BuildIsolation() = default;
    BuildIsolation(Kind k) : kind(k) {} // NOLINT(google-explicit-constructor)
    BuildIsolation(Kind k, std::vector<yv::PackageName> pkgs)
        : kind(k), packages(std::move(pkgs)) {}

    static BuildIsolation isolated() { return BuildIsolation(Kind::Isolated); }
    static BuildIsolation shared() { return BuildIsolation(Kind::Shared); }
    static BuildIsolation shared_package(std::vector<yv::PackageName> pkgs) {
        return BuildIsolation(Kind::SharedPackage, std::move(pkgs));
    }

    bool is_isolated() const noexcept { return kind == Kind::Isolated; }
    bool is_shared() const noexcept { return kind == Kind::Shared; }
    bool is_shared_package() const noexcept { return kind == Kind::SharedPackage; }
    bool uses_shared_environment() const noexcept { return kind != Kind::Isolated; }

    /// Проверить, разрешён ли доступ к пакету из общего окружения сборки.
    bool includes(const yv::PackageName& name) const noexcept;

    std::string to_string() const;
    bool operator==(const BuildIsolation& other) const = default;
};

// ============================================================================
// HashStrategy — политика работы с хешами дистрибутивов (uv-types::hash)
// ============================================================================

enum class HashStrategy : std::uint8_t {
    None,            // Хеши не проверяются и не генерируются
    Generate,        // Генерировать и записывать хеши в вывод
    Validate,        // Проверять хеши загружаемых артефактов
    ValidateArchive, // Проверять хеши архивов с обязательным наличием
};

std::string_view hash_strategy_to_string(HashStrategy strategy) noexcept;
bool hash_strategy_requires_hashes(HashStrategy strategy) noexcept;
bool hash_strategy_generates_hashes(HashStrategy strategy) noexcept;

// ============================================================================
// InFlight — дедупликация параллельных загрузок и сборок в процессе (OnceMap)
// ============================================================================

struct InFlightResult {
    bool ok{true};
    std::optional<yv::dist::CachedDist> dist;
    std::string error;

    static InFlightResult success(yv::dist::CachedDist d) {
        InFlightResult r;
        r.ok = true;
        r.dist = std::move(d);
        return r;
    }
    static InFlightResult failure(std::string msg) {
        InFlightResult r;
        r.ok = false;
        r.error = std::move(msg);
        return r;
    }
};

class InFlight {
public:
    using Map = yv::OnceMap<yv::dist::DistributionId, InFlightResult>;

    InFlight() = default;

    Map& downloads() noexcept { return downloads_; }
    const Map& downloads() const noexcept { return downloads_; }
    Map& builds() noexcept { return builds_; }
    const Map& builds() const noexcept { return builds_; }

    /// Зарегистрировать задачу загрузки; возвращает true, если вызывающий владеет задачей.
    bool register_download(const yv::dist::DistributionId& id);
    void complete_download(const yv::dist::DistributionId& id, InFlightResult result);
    std::optional<InFlightResult> get_download(const yv::dist::DistributionId& id) const;
    InFlightResult wait_download(const yv::dist::DistributionId& id);

    /// Зарегистрировать задачу сборки; возвращает true, если вызывающий владеет задачей.
    bool register_build(const yv::dist::DistributionId& id);
    void complete_build(const yv::dist::DistributionId& id, InFlightResult result);
    std::optional<InFlightResult> get_build(const yv::dist::DistributionId& id) const;
    InFlightResult wait_build(const yv::dist::DistributionId& id);

    /// Выполнить загрузку один раз для данного ключа; параллельные вызовы ждут результат.
    template <typename Fn>
    InFlightResult download_once(const yv::dist::DistributionId& id, Fn&& fn) {
        return run_once(downloads_, id, std::forward<Fn>(fn));
    }

    /// Выполнить сборку один раз для данного ключа; параллельные вызовы ждут результат.
    template <typename Fn>
    InFlightResult build_once(const yv::dist::DistributionId& id, Fn&& fn) {
        return run_once(builds_, id, std::forward<Fn>(fn));
    }

    /// Очистить оба трекера.
    void clear();

private:
    template <typename Fn>
    static InFlightResult run_once(Map& map,
                                   const yv::dist::DistributionId& id,
                                   Fn&& fn) {
        if (map.register_key(id)) {
            InFlightResult result;
            try {
                result = std::invoke(std::forward<Fn>(fn));
            } catch (const std::exception& e) {
                result = InFlightResult::failure(e.what());
            } catch (...) {
                result = InFlightResult::failure("unknown error in in-flight task");
            }
            map.done(id, result);
            return result;
        }
        return map.wait(id);
    }

    Map downloads_;
    Map builds_;
};

// ============================================================================
// InstalledPackagesProvider — провайдер установленных дистрибутивов
// ============================================================================

class InstalledPackagesProvider {
public:
    virtual ~InstalledPackagesProvider() = default;

    /// Все установленные дистрибутивы окружения.
    virtual std::vector<yv::dist::InstalledDist> iter() const = 0;

    /// Установленные дистрибутивы с указанным именем (может быть несколько при дубликатах).
    virtual std::vector<yv::dist::InstalledDist> get_packages(
        const yv::PackageName& name) const = 0;

    /// Есть ли установленные пакеты (быстрая проверка).
    virtual bool is_empty() const { return iter().empty(); }
};

class EmptyInstalledPackages final : public InstalledPackagesProvider {
public:
    std::vector<yv::dist::InstalledDist> iter() const override { return {}; }
    std::vector<yv::dist::InstalledDist> get_packages(
        const yv::PackageName&) const override {
        return {};
    }
    bool is_empty() const override { return true; }
};

// ============================================================================
// SourceBuildTrait — абстрактный интерфейс сборки из исходных дистрибутивов
// ============================================================================

class SourceBuildTrait {
public:
    virtual ~SourceBuildTrait() = default;

    /// Собрать wheel и вернуть путь к готовому `.whl`-файлу.
    virtual std::filesystem::path build_wheel() = 0;

    /// Собрать sdist (опционально; nullptr/empty, если бэкенд не поддерживает).
    virtual std::optional<std::filesystem::path> build_sdist() = 0;

    /// Собрать editable-wheel и вернуть путь к `.whl`-файлу.
    virtual std::filesystem::path build_editable() = 0;

    /// Подготовить метаданные без полной сборки (`prepare_metadata_for_build_wheel`).
    virtual yv::pypi::Metadata23 prepare_metadata() = 0;
};

// ============================================================================
// BuildStack — отслеживание активных сборок (защита от циклов)
// ============================================================================

class BuildStack {
public:
    bool contains(const yv::dist::DistributionId& id) const;
    bool push(const yv::dist::DistributionId& id);
    void pop(const yv::dist::DistributionId& id);
    std::size_t size() const noexcept;
    void clear();

private:
    mutable std::mutex mtx_;
    std::unordered_set<yv::dist::DistributionId, yv::dist::DistributionId::Hash> stack_;
};

// ============================================================================
// BuildContext — абстрактный контекст сборки (uv-types::traits::BuildContext)
// ============================================================================

class BuildContext {
public:
    virtual ~BuildContext() = default;

    /// Доступ к кэшу сборки и колес.
    virtual const yv::cache::Cache& cache() const = 0;

    /// Целевой интерпретатор Python.
    virtual const yv::python::Interpreter& interpreter() const = 0;

    /// Настройки сборки (no-binary, no-build, изоляция и т.д.).
    virtual const yv::configuration::BuildOptions& build_options() const = 0;

    /// Дополнительные конфигурационные настройки сборки (PEP 517 config_settings).
    virtual const yv::dist::ConfigSettings& config_settings() const = 0;

    /// Режим изоляции среды сборки.
    virtual BuildIsolation build_isolation() const = 0;

    /// Инициализировать сборку исходного дистрибутива и вернуть билдер.
    virtual std::unique_ptr<SourceBuildTrait> setup_build(
        const yv::dist::DistributionId& source_id,
        const std::filesystem::path& source_path,
        const std::optional<std::string>& subdirectory,
        bool editable,
        const std::filesystem::path& wheel_dir) = 0;
};

} // namespace yv::types
