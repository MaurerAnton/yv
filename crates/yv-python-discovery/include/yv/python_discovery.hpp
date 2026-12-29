#pragma once

// yv-python-discovery: обнаружение интерпретаторов Python (ExecutableQuery, PythonDiscovery)
// Паритет с upstream crates/uv-python-discovery (discovery.rs, virtualenv_discovery.rs)
// Пространство имён: yv::python

#include "yv/errors.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/python_managed.hpp"
#include "yv/python_types.hpp"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace yv::python {

// ============================================================================
// Кэш опроса интерпретаторов (дедупликация и повторное использование)
// ============================================================================

class ProbeCache {
public:
    ProbeCache() = default;

    /// Опросить интерпретатор по пути (с кэшированием по каноническому пути).
    std::optional<Interpreter> probe(
        const std::filesystem::path& executable,
        PythonSource source = PythonSource::SearchPath);

    /// Проверить, был ли путь уже опрошен.
    bool contains(const std::filesystem::path& executable) const;

    /// Очистить кэш.
    void clear();

private:
    mutable std::mutex mu_;
    std::unordered_map<std::string, std::optional<Interpreter>> cache_;
};

/// Глобальный кэш опроса (паритет с upstream DISCOVERY_CACHE).
ProbeCache& global_probe_cache();

// ============================================================================
// Ошибки обнаружения
// ============================================================================

struct DiscoveryError : public std::runtime_error {
    enum class Kind : uint8_t {
        PythonNotFound,
        NoMatchingInterpreter,
        DownloadRequired,
        DownloadNotAllowed,
        InvalidEnvironment,
        Io,
    };

    Kind kind{Kind::PythonNotFound};
    PythonRequest request;
    yv::Hints hints;
    std::optional<ManagedPythonDownload> suggested_download;

    DiscoveryError(Kind k,
                   std::string msg,
                   PythonRequest req = {},
                   yv::Hints h = yv::Hints::none(),
                   std::optional<ManagedPythonDownload> dl = std::nullopt)
        : std::runtime_error(std::move(msg))
        , kind(k)
        , request(std::move(req))
        , hints(std::move(h))
        , suggested_download(std::move(dl)) {}
};

// ============================================================================
// Обнаружение виртуального окружения проекта
// ============================================================================

/// Проверить, является ли путь виртуальным окружением (каталог с pyvenv.cfg или exe внутри venv).
bool is_virtualenv(const std::filesystem::path& path);

/// Найти каталог site-packages виртуального окружения (перегрузка с авто-версией из pyvenv.cfg).
std::optional<std::filesystem::path> find_venv_site_packages(const std::filesystem::path& venv_dir);

/// Найти виртуальное окружение проекта (.venv, venv, env) в рабочей директории и её родителях.
std::optional<std::filesystem::path> find_project_virtualenv(const std::filesystem::path& working_dir);

/// Получить путь к исполняемому файлу Python внутри каталога виртуального окружения.
std::optional<std::filesystem::path> virtualenv_python_executable(
    const std::filesystem::path& venv_dir);

// ============================================================================
// Цели (venues) поиска и ExecutableQuery
// ============================================================================

/// Тип площадки/источника поиска интерпретатора.
enum class VenueKind : uint8_t {
    ProvidedPath,
    Managed,
    ActiveVirtualEnv,
    CondaPrefix,
    DiscoveredVirtualEnv,
    SearchPath,
    SystemPaths,
    WindowsRegistry,
};

struct DiscoveryVenue {
    VenueKind kind{VenueKind::SearchPath};
    std::filesystem::path path;
    PythonSource source{PythonSource::SearchPath};

    static DiscoveryVenue provided_path(std::filesystem::path p);
    static DiscoveryVenue managed(std::filesystem::path root = {});
    static DiscoveryVenue active_virtualenv(std::filesystem::path dir);
    static DiscoveryVenue conda_prefix(std::filesystem::path dir);
    static DiscoveryVenue discovered_virtualenv(std::filesystem::path dir);
    static DiscoveryVenue search_path();
    static DiscoveryVenue system_paths();
    static DiscoveryVenue windows_registry();
};

/// Результат выполнения запроса обнаружения (с учётом возможности автозагрузки).
struct DiscoveryOutcome {
    /// Найденный интерпретатор (если найден локально).
    std::optional<Interpreter> interpreter;

    /// Требуется скачать управляемую установку (при PythonDownloads::Automatic).
    bool download_required{false};

    /// Предлагаемая загрузка управляемой установки (если download_required == true).
    std::optional<ManagedPythonDownload> download;
};

/// Исполняемый запрос обнаружения интерпретатора Python.
class ExecutableQuery {
public:
    ExecutableQuery() = default;

    /// Создать запрос из PythonRequest и базовых настроек.
    static ExecutableQuery from_request(
        PythonRequest request,
        PythonPreference preference = PythonPreference::Managed,
        PythonDownloads downloads = PythonDownloads::Automatic,
        EnvironmentPreference environment_preference = EnvironmentPreference::Any,
        std::optional<std::filesystem::path> managed_python_dir = std::nullopt);

    /// Ограничить поиск определённым типом окружения (аналог upstream).
    ExecutableQuery with_environment_preference(EnvironmentPreference pref) const;

    /// Задать политику загрузки Python.
    ExecutableQuery with_downloads(PythonDownloads policy) const;

    /// Задать предпочтение между управляемым и системным Python.
    ExecutableQuery with_preference(PythonPreference pref) const;

    /// Задать рабочую директорию (для .venv) и/или активное окружение.
    ExecutableQuery with_working_directory(const std::filesystem::path& dir) const;
    ExecutableQuery with_virtualenv(std::optional<std::filesystem::path> venv) const;
    ExecutableQuery with_conda_prefix(std::optional<std::filesystem::path> prefix) const;
    ExecutableQuery with_managed_python_dir(std::optional<std::filesystem::path> dir) const;
    ExecutableQuery with_mirror(PythonInstallMirror mirror) const;
    ExecutableQuery with_probe_cache(ProbeCache* cache) const;
    ExecutableQuery with_custom_paths(std::vector<std::filesystem::path> dirs) const;
    ExecutableQuery with_custom_venue(DiscoveryVenue venue) const;

    /// Добавить пользовательскую площадку/путь для поиска (в порядке добавления).
    ExecutableQuery& add_venue(DiscoveryVenue venue);
    ExecutableQuery& add_venue(const std::filesystem::path& path,
                               PythonSource source = PythonSource::ProvidedPath);

    /// Доступ к полям запроса.
    const PythonRequest& request() const noexcept { return request_; }
    PythonPreference preference() const noexcept { return preference_; }
    PythonDownloads downloads() const noexcept { return downloads_; }
    EnvironmentPreference environment_preference() const noexcept {
        return environment_preference_;
    }
    const std::vector<DiscoveryVenue>& venues() const noexcept { return custom_venues_; }

    /// Выполнить поиск и вернуть найденный Interpreter или ошибку.
    /// Если требуется скачивание и разрешено Automatic, возвращает ошибку DownloadRequired
    /// с заполненным suggested_download (или скачанный результат в perform_with_outcome).
    std::variant<Interpreter, DiscoveryError> perform() const;

    /// Выполнить поиск и вернуть подробный результат (может сигнализировать download_required).
    std::variant<DiscoveryOutcome, DiscoveryError> perform_with_outcome() const;

private:
    PythonRequest request_;
    PythonPreference preference_{PythonPreference::Managed};
    PythonDownloads downloads_{PythonDownloads::Automatic};
    EnvironmentPreference environment_preference_{EnvironmentPreference::Any};
    std::optional<std::filesystem::path> managed_python_dir_;
    std::optional<std::filesystem::path> virtualenv_;
    std::optional<std::filesystem::path> conda_prefix_;
    std::optional<std::filesystem::path> working_directory_;
    std::optional<PythonInstallMirror> mirror_;
    ProbeCache* cache_{nullptr};
    std::vector<std::filesystem::path> custom_paths_;
    std::vector<DiscoveryVenue> custom_venues_;
};

// ============================================================================
// PythonDiscovery — основной фасад обнаружения Python в системе
// ============================================================================

class PythonDiscovery {
public:
    PythonDiscovery() = default;

    /// Создать дискаверер из настроек или переменных окружения по умолчанию.
    static PythonDiscovery from_settings_or_default(
        PythonPreference preference = PythonPreference::Managed,
        PythonDownloads downloads = PythonDownloads::Automatic,
        EnvironmentPreference environment_preference = EnvironmentPreference::Any,
        std::optional<std::filesystem::path> managed_python_dir = std::nullopt,
        std::optional<std::filesystem::path> virtualenv = std::nullopt,
        std::optional<std::filesystem::path> working_directory = std::nullopt);

    /// Построить ExecutableQuery для данного запроса PythonRequest.
    ExecutableQuery query(const PythonRequest& request) const;

    /// Найти интерпретатор, удовлетворяющий запросу.
    std::variant<Interpreter, DiscoveryError> find(const PythonRequest& request) const;

    /// Найти все интерпретаторы Python на системе (дедупликация по каноническому пути).
    std::vector<Interpreter> find_all() const;

    /// Найти все интерпретаторы, удовлетворяющие запросу (без раннего выхода).
    std::vector<Interpreter> find_all_matching(const PythonRequest& request) const;

    /// Предоставить общий кэш опроса (для тестов / инвалидации).
    void set_probe_cache(ProbeCache* cache) { cache_ = cache; }

    /// Задать пользовательские пути поиска (переопределяет PATH в тестах).
    void set_custom_paths(std::vector<std::filesystem::path> dirs) {
        custom_paths_ = std::move(dirs);
    }

    void set_managed_python_dir(std::optional<std::filesystem::path> dir) {
        managed_python_dir_ = std::move(dir);
    }

    void set_virtualenv(std::optional<std::filesystem::path> venv) {
        virtualenv_ = std::move(venv);
    }

    void set_conda_prefix(std::optional<std::filesystem::path> prefix) {
        conda_prefix_ = std::move(prefix);
    }

    void set_working_directory(std::optional<std::filesystem::path> dir) {
        working_directory_ = std::move(dir);
    }

    void set_preference(PythonPreference pref) { preference_ = pref; }
    void set_downloads(PythonDownloads policy) { downloads_ = policy; }
    void set_environment_preference(EnvironmentPreference pref) {
        environment_preference_ = pref;
    }

    PythonPreference preference() const noexcept { return preference_; }
    PythonDownloads downloads() const noexcept { return downloads_; }
    EnvironmentPreference environment_preference() const noexcept {
        return environment_preference_;
    }

private:
    PythonPreference preference_{PythonPreference::Managed};
    PythonDownloads downloads_{PythonDownloads::Automatic};
    EnvironmentPreference environment_preference_{EnvironmentPreference::Any};
    std::optional<std::filesystem::path> managed_python_dir_;
    std::optional<std::filesystem::path> virtualenv_;
    std::optional<std::filesystem::path> conda_prefix_;
    std::optional<std::filesystem::path> working_directory_;
    ProbeCache* cache_{nullptr};
    std::vector<std::filesystem::path> custom_paths_;
};

// ============================================================================
// Вспомогательные функции проверки совпадения интерпретатора с запросом
// ============================================================================

/// Проверить, соответствует ли найденный интерпретатор запросу PythonRequest.
bool interpreter_matches_request(const Interpreter& interp, const PythonRequest& request);

/// Нормализовать строку реализации интерпретатора в ImplementationName (если известна).
std::optional<ImplementationName> interpreter_implementation_name(const Interpreter& interp);

} // namespace yv::python
