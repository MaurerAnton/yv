#pragma once

// yv-python-types: файл версии Python (.python-version / .python-versions)
// Паритет с upstream uv-python-discovery/src/version_files.rs
// Пространство имён: yv::python

#include "yv/python_types/request.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::python {

/// Имя файла фиксации версии Python.
inline constexpr std::string_view PYTHON_VERSION_FILENAME = ".python-version";

/// Имя файла множественных версий Python.
inline constexpr std::string_view PYTHON_VERSIONS_FILENAME = ".python-versions";

/// Какому файлу отдавать предпочтение при обнаружении.
enum class FilePreference : uint8_t {
    Version = 0,
    Versions = 1,
};

/// Включено ли обнаружение конфигурационных файлов.
enum class ConfigDiscovery : uint8_t {
    Enabled = 0,
    Disabled = 1,
};

inline constexpr bool config_discovery_enabled(ConfigDiscovery d) noexcept {
    return d == ConfigDiscovery::Enabled;
}

inline constexpr ConfigDiscovery config_discovery_from_args(bool no_config) noexcept {
    return no_config ? ConfigDiscovery::Disabled : ConfigDiscovery::Enabled;
}

/// Параметры обнаружения файла версии Python.
struct DiscoveryOptions {
    /// Директория, на которой останавливается обход родителей.
    std::optional<std::filesystem::path> stop_discovery_at;
    /// Режим обнаружения конфигурации.
    ConfigDiscovery config_discovery{ConfigDiscovery::Enabled};
    /// Предпочтение между `.python-version` и `.python-versions`.
    FilePreference preference{FilePreference::Version};
    /// Игнорировать локальные файлы (искать только глобальный).
    bool no_local{false};

    DiscoveryOptions& with_config_discovery(ConfigDiscovery v) {
        config_discovery = v;
        return *this;
    }
    DiscoveryOptions& with_preference(FilePreference v) {
        preference = v;
        return *this;
    }
    DiscoveryOptions& with_stop_discovery_at(std::optional<std::filesystem::path> v) {
        stop_discovery_at = std::move(v);
        return *this;
    }
    DiscoveryOptions& with_no_local(bool v) {
        no_local = v;
        return *this;
    }
};

/// Файл версии Python (`.python-version` или `.python-versions`).
class PythonVersionFile {
public:
    /// Создать пустой файл версии по пути (файл ещё не создаётся, см. write()).
    explicit PythonVersionFile(std::filesystem::path path);

    /// Найти файл версии в рабочей директории или её родителях (затем в глобальном конфиге).
    static std::optional<PythonVersionFile> discover(const std::filesystem::path& working_directory,
                                                     const DiscoveryOptions& options = {});

    /// Прочитать файл версии по пути. Возвращает std::nullopt, если файл не найден.
    static std::optional<PythonVersionFile> try_from_path(const std::filesystem::path& path);

    /// Попытаться открыть глобальный `.python-version` (из UV_CONFIG_FILE/XDG_CONFIG_HOME).
    static std::optional<PythonVersionFile> global();

    /// Создать объект для фиксации версии в `dir/.python-version` и сразу записать его.
    static PythonVersionFile pin(const std::filesystem::path& dir,
                                 const PythonRequest& request);

    /// Создать объект для фиксации списка версий в `dir/.python-version` и записать.
    static PythonVersionFile pin_versions(const std::filesystem::path& dir,
                                          const std::vector<PythonRequest>& requests);

    const std::filesystem::path& path() const noexcept { return path_; }
    std::string file_name() const;

    bool is_global() const;

    /// Первый запрос версии из файла, если есть.
    const PythonRequest* version() const noexcept;

    /// Все запросы версий из файла.
    const std::vector<PythonRequest>& versions() const noexcept { return versions_; }

    /// Копия списка версий.
    std::vector<PythonRequest> into_versions() const { return versions_; }

    /// Первый запрос версии (по значению).
    std::optional<PythonRequest> into_version() const;

    /// Заменить список версий в объекте (без записи на диск).
    PythonVersionFile with_versions(std::vector<PythonRequest> versions) const;

    /// Зафиксировать одну версию в этот файл и записать на диск.
    void pin(const PythonRequest& request) const;

    /// Записать текущий список версий в файл на диск атомарно.
    void write() const;

private:
    static std::optional<std::filesystem::path> find_nearest(const std::filesystem::path& path,
                                                             const DiscoveryOptions& options);
    static std::optional<std::filesystem::path> find_in_directory(
        const std::filesystem::path& dir, const DiscoveryOptions& options);
    static std::optional<std::filesystem::path> find_global(const DiscoveryOptions& options);

    std::filesystem::path path_;
    std::vector<PythonRequest> versions_;
};

} // namespace yv::python
