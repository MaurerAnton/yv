#pragma once

// yv-python: обратно совместимый фасад для управления и обнаружения Python
// Делегирует в yv_python_interpreter, yv_python_managed и yv_python_discovery.

#include "yv/pep440.hpp"
#include "yv/python_discovery.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/python_managed.hpp"
#include "yv/python_types.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv::python {

// ============================================================
// Совместимая версия Python (упрощённая обёртка)
// ============================================================
struct LegacyPythonVersion {
    uint64_t major{0};
    uint64_t minor{0};
    uint64_t patch{0};
    std::string prerelease;   // например, "a5", "rc1"

    static std::optional<LegacyPythonVersion> parse(std::string_view s);
    std::string to_string() const;
    auto operator<=>(const LegacyPythonVersion&) const = default;
    bool operator==(const LegacyPythonVersion&) const = default;
};

// ============================================================
// Информация об интерпретаторе (совместимый фасад)
// ============================================================
struct BridgeInterpreter {
    std::string path;                // абсолютный путь к исполняемому файлу Python
    uint64_t major{0};
    uint64_t minor{0};
    uint64_t patch{0};
    std::string prerelease;
    std::string implementation;      // "cpython", "pypy", ...
    std::string arch;                // "x86_64", "aarch64"
    std::string os;                  // "linux", "darwin", "win32"
    std::string prefix;              // sys.prefix
    std::string site_packages;       // каталог purelib / site-packages

    std::string version_string() const;
    bool is_valid() const { return !path.empty() && major > 0; }
};

struct InterpreterInfo {
    std::string path;
    LegacyPythonVersion version;
    std::string implementation;
    std::string arch;
    std::string os;
    std::string prefix;
    std::string site_packages;
    std::vector<std::string> tags;

    static std::optional<InterpreterInfo> from_path(const std::filesystem::path& python_exe);
    static std::optional<InterpreterInfo> from_system();
    static std::optional<InterpreterInfo> from_virtualenv(const std::filesystem::path& venv);

    bool is_valid() const { return !path.empty() && version.major > 0; }
    uint64_t major() const { return version.major; }
    uint64_t minor() const { return version.minor; }

    std::string to_string() const;
};

// ============================================================
// Управляемая установка Python (совместимый фасад)
// ============================================================
struct PythonInstallation {
    LegacyPythonVersion version;
    std::string path;
    std::string executable;
    std::string implementation;
    std::string arch;
    std::string os;
    std::chrono::system_clock::time_point installed_at;
    bool is_default{false};

    InterpreterInfo to_interpreter_info() const;
    std::string to_string() const;
};

// ============================================================
// Загрузка Python (совместимый фасад)
// ============================================================
struct PythonDownloadInfo {
    LegacyPythonVersion version;
    std::string url;
    std::string sha256;
    uint64_t size{0};
    std::string arch;
    std::string os;
    std::string kind;

    static std::vector<PythonDownloadInfo> fetch_available();
    static std::vector<PythonDownloadInfo> available_for_platform();
};

// ============================================================
// Запрос Python (совместимый фасад)
// ============================================================
struct LegacyPythonRequest {
    std::optional<std::string> version_spec;
    std::optional<std::string> implementation;
    bool prerelease{false};

    explicit LegacyPythonRequest(const std::string& spec = {}) : version_spec(spec) {}

    bool matches(const LegacyPythonVersion& ver) const;
    std::string to_string() const;
};

// ============================================================
// Менеджер Python (делегирует в новые крейты)
// ============================================================
class PythonManager {
public:
    PythonManager() = default;

    /// Найти все интерпретаторы Python в PATH, управляемых установках и pyenv
    std::vector<InterpreterInfo> find_all();

    /// Найти интерпретатор, удовлетворяющий запросу
    std::optional<InterpreterInfo> find(const LegacyPythonRequest& request);

    /// Найти конкретную версию Python
    std::optional<InterpreterInfo> find_version(const std::string& version);

    /// Список управляемых установок
    std::vector<PythonInstallation> list_installed();

    /// Список доступных для загрузки версий
    std::vector<PythonDownloadInfo> list_available(bool include_prerelease = false);

    /// Загрузить и установить выбранную версию
    std::optional<PythonInstallation> install(const LegacyPythonRequest& request);

    /// Удалить управляемую установку по версии
    bool uninstall(const LegacyPythonVersion& version);

    /// Корневой каталог управляемых установок
    static std::filesystem::path install_root();

    /// Зафиксировать версию Python в .python-version
    bool pin(const std::string& version, const std::filesystem::path& project_dir = ".");

private:
    std::vector<InterpreterInfo> search_pyenv();
};

namespace detail {
    std::optional<LegacyPythonVersion> parse_version_output(const std::string& output);
    std::string python_exe_name();
    std::string python_lib_name(const LegacyPythonVersion& ver);
}

// ============================================================
// Внутренний мост к новым крейтам (реализация в src/bridge.cpp)
// ============================================================
namespace bridge {
    BridgeInterpreter to_bridge(const Interpreter& interp);
    std::optional<BridgeInterpreter> query_interpreter(const std::filesystem::path& exe);
    std::optional<BridgeInterpreter> find_default_interpreter();
    std::vector<BridgeInterpreter> find_all_interpreters();
    std::optional<BridgeInterpreter> discover_python(const std::string& version_spec);
    std::vector<std::pair<std::string, std::string>> list_managed_installations(
        const std::string& root = "");
    bool remove_managed_installation(const std::string& root, const std::string& dir_name);
} // namespace bridge

} // namespace yv::python
