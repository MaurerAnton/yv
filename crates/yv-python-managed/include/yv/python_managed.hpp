#pragma once

// yv-python-managed: управляемые установки Python (ManagedPythonInstallations,
// ManagedPythonInstallation, PythonInstallMirror, ManagedPythonDownload)
// Паритет с upstream crates/uv-python-managed (managed.rs, downloads.rs)
// Пространство имён: yv::python

#include "yv/platform.hpp"
#include "yv/python_interpreter.hpp"
#include "yv/python_types.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::python {

// ============================================================================
// Ошибки управляемых установок и загрузок
// ============================================================================

struct ManagedPythonError : public std::runtime_error {
    enum class Kind : uint8_t {
        Io,
        ParseKey,
        Download,
        Extract,
        Lock,
        NotFound,
        InvalidInstallation,
        UnsupportedPlatform,
    };

    Kind kind{Kind::Io};

    ManagedPythonError(Kind k, std::string msg)
        : std::runtime_error(std::move(msg)), kind(k) {}
};

// ============================================================================
// Зеркала загрузки (UV_PYTHON_INSTALL_MIRROR, UV_PYPY_INSTALL_MIRROR, UV_ASTRAL_MIRROR_URL)
// ============================================================================

struct PythonInstallMirror {
    /// Базовый URL зеркала для python-build-standalone (CPython).
    std::optional<std::string> cpython;

    /// Базовый URL зеркала для PyPy.
    std::optional<std::string> pypy;

    /// Базовый URL зеркала для GraalPy.
    std::optional<std::string> graalpy;

    /// Общее зеркало Astral (UV_ASTRAL_MIRROR_URL / ASTRAL_MIRROR_BASE_URL).
    std::optional<std::string> astral_base;

    /// Прочитать зеркала из переменных окружения и явных значений.
    static PythonInstallMirror from_env(
        std::optional<std::string> cpython_override = std::nullopt,
        std::optional<std::string> pypy_override = std::nullopt,
        std::optional<std::string> graalpy_override = std::nullopt);

    /// Построить URL загрузки для python-build-standalone (CPython).
    /// Формат: {mirror}/astral-sh/python-build-standalone/releases/download/{tag}/{filename}
    /// или {mirror}/{tag}/{filename} (при ASTRA_MIRROR_BASE_URL / прямом зеркале UV_PYTHON_INSTALL_MIRROR).
    std::string build_pbs_url(std::string_view tag, std::string_view filename) const;

    /// Построить URL загрузки для PyPy.
    std::string build_pypy_url(std::string_view filename) const;

    /// Построить URL загрузки для GraalPy.
    std::string build_graalpy_url(std::string_view tag, std::string_view filename) const;

    PythonInstallMirror& with_cpython(std::string url) {
        cpython = std::move(url);
        return *this;
    }
    PythonInstallMirror& with_pypy(std::string url) {
        pypy = std::move(url);
        return *this;
    }
};

// ============================================================================
// ManagedPythonInstallation — одна установка управляемого Python
// ============================================================================

class ManagedPythonInstallation {
public:
    ManagedPythonInstallation() = default;

    ManagedPythonInstallation(PythonInstallationKey key, std::filesystem::path root);

    /// Ключ установки (cpython-3.12.8-linux-x86_64-gnu).
    const PythonInstallationKey& key() const noexcept { return key_; }

    /// Корневой каталог установки (<python_dir>/<key>).
    const std::filesystem::path& root() const noexcept { return root_; }

    /// Имя каталога (каноническая строка ключа).
    std::string directory_name() const { return key_.to_string(); }

    /// Путь к исполняемому файлу Python (<root>/bin/python3, ...).
    std::filesystem::path executable() const;

    /// Путь к исполняемому файлу с minor-версией (<root>/bin/python3.12).
    std::filesystem::path executable_minor() const;

    /// Путь к каноническому исполняемому файлу без версии (<root>/bin/python).
    std::filesystem::path executable_default() const;

    /// Версия Python установки.
    PythonVersion version() const { return key_.version(); }

    /// Имя реализации ("cpython", "pypy", "graalpy", "pyodide").
    std::string implementation() const { return std::string(key_.implementation.long_name()); }

    /// Путь к файлу-маркеру завершения установки (INSTALLATION_COMPLETE).
    std::filesystem::path complete_marker() const;

    /// Установка завершена (существует INSTALLATION_COMPLETE).
    bool is_complete() const;

    /// Валидна ли установка (каталог + маркер + исполняемый файл).
    bool is_valid() const;

    /// Проверить наличие и права на исполнение; при необходимости восстановить симлинк bin/python.
    bool ensure_executable() const;

    /// Пометить установку завершённой (записать INSTALLATION_COMPLETE).
    void mark_complete() const;

    /// Проверить, соответствует ли обнаруженный интерпретатор данной установке.
    bool same_interpreter(const Interpreter& interp) const;

    bool operator==(const ManagedPythonInstallation& other) const {
        return key_ == other.key_ && root_ == other.root_;
    }
    bool operator!=(const ManagedPythonInstallation& other) const { return !(*this == other); }

private:
    PythonInstallationKey key_;
    std::filesystem::path root_;
};

// ============================================================================
// ManagedPythonInstallations — реестр управляемых установок в каталоге
// ============================================================================

class ManagedPythonInstallations {
public:
    ManagedPythonInstallations() = default;

    explicit ManagedPythonInstallations(std::filesystem::path root);

    /// Создать реестр из настроек или пути по умолчанию (~/.local/share/uv/python / cache/python).
    static ManagedPythonInstallations from_settings_or_default(
        std::optional<std::filesystem::path> python_install_dir = std::nullopt);

    /// Корневой каталог управляемых установок.
    const std::filesystem::path& root() const noexcept { return root_; }

    /// Найти все валидные установки в корневом каталоге (отсортированы по ключу).
    std::vector<ManagedPythonInstallation> find_all() const;

    /// Найти установки, удовлетворяющие VersionRequest (и реализации, если задана).
    std::vector<ManagedPythonInstallation> find_version(
        const VersionRequest& version,
        std::optional<ImplementationName> implementation = std::nullopt) const;

    /// Найти конкретную установку по ключу.
    std::optional<ManagedPythonInstallation> find_key(const PythonInstallationKey& key) const;

    /// Создать каталог установки <root>/<key>/ и вернуть ManagedPythonInstallation.
    std::variant<ManagedPythonInstallation, ManagedPythonError> create_installation_directory(
        const PythonInstallationKey& key) const;

    /// Зарегистрировать существующий каталог установки (проверка ключа и пути).
    std::variant<ManagedPythonInstallation, ManagedPythonError> add(
        const std::filesystem::path& installation_dir) const;

    /// Удалить управляемую установку с диска (блокировка .lock + полное удаление каталога).
    bool remove(const ManagedPythonInstallation& installation) const;

    /// Каталог ссылок на исполняемые файлы (~/.local/bin на Unix).
    static std::optional<std::filesystem::path> executable_dir();

    /// Создать/обновить ссылку на исполняемый файл в каталоге ссылок.
    static bool create_link_to_executable(const std::filesystem::path& link_dir,
                                          const std::filesystem::path& executable,
                                          const std::string& name);

private:
    std::filesystem::path root_;
};

// ============================================================================
// ManagedPythonDownload — загрузка и распаковка управляемой установки
// ============================================================================

struct ManagedPythonDownload {
    /// Ключ устанавливаемой версии (например cpython-3.12.8-linux-x86_64-gnu).
    PythonInstallationKey key;

    /// Имя файла архива (например cpython-3.12.8+20250115-x86_64-unknown-linux-gnu-install_only.tar.gz).
    std::string archive_filename;

    /// Тег релиза python-build-standalone (например 20250115).
    std::string release_tag;

    /// Список URL для попытки загрузки по порядку.
    std::vector<std::string> urls;

    /// Ожидаемая контрольная сумма SHA-256 (если известна).
    std::optional<std::string> sha256;

    /// Построить загрузку по PythonDownloadRequest (заполняет платформу и ключ).
    static std::variant<ManagedPythonDownload, ManagedPythonError> from_request(
        const PythonDownloadRequest& request,
        PythonInstallMirror mirror = {});

    /// Построить загрузку по ключу установки.
    static std::variant<ManagedPythonDownload, ManagedPythonError> from_key(
        const PythonInstallationKey& key,
        PythonInstallMirror mirror = {});

    /// URL-адреса загрузки.
    std::vector<std::string> download_urls() const { return urls; }

    /// Скачать архив в cache_dir (через libcurl) и вернуть путь к файлу.
    std::variant<std::filesystem::path, ManagedPythonError> download_to(
        const std::filesystem::path& download_dir,
        const std::filesystem::path& cache_dir = {}) const;

    /// Распаковать скачанный архив и установить в python_install_dir с созданием INSTALLATION_COMPLETE.
    std::variant<ManagedPythonInstallation, ManagedPythonError> extract_and_install(
        const std::filesystem::path& archive_path,
        const std::filesystem::path& python_install_dir,
        const std::filesystem::path& cache_dir = {}) const;

    /// Скачать (если нужно) и установить в python_install_dir.
    std::variant<ManagedPythonInstallation, ManagedPythonError> download_and_install(
        const std::filesystem::path& python_install_dir,
        const std::filesystem::path& cache_dir = {}) const;
};

// ============================================================================
// Вспомогательные функции загрузчика
// ============================================================================

/// Загрузить URL в файл через libcurl (без shell-вызовов). Возвращает 0 при успехе.
std::variant<std::monostate, ManagedPythonError> download_url_to_file(
    const std::string& url,
    const std::filesystem::path& dest_file,
    int timeout_secs = 120);

/// Вычислить SHA-256 файла в hex-строке (пустая строка при ошибке).
std::string sha256_file_hex(const std::filesystem::path& file);

/// Сформировать имя файла архива python-build-standalone для ключа установки.
std::string pbs_archive_filename(const PythonInstallationKey& key, std::string_view release_tag);

/// Вернуть тег релиза python-build-standalone по умолчанию (или из env UV_PYTHON_DOWNLOADS_RELEASE_TAG).
std::string default_pbs_release_tag();

} // namespace yv::python
