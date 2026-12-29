#pragma once

// yv-build-frontend/config.hpp: конфигурация бэкенда сборки PEP 517 / PEP 518,
// ошибки фронтенда сборки и структуры результата (порт uv-build-frontend).
// Пространство имён: yv::build_frontend

#include "yv/distribution_types.hpp"
#include "yv/errors.hpp"
#include "yv/pep508.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::build_frontend {

namespace fs = std::filesystem;

// ============================================================
// BuildFrontendError
// ============================================================

enum class BuildFrontendErrorKind : std::uint8_t {
    InvalidPyproject,
    BackendNotFound,
    BackendError,
    SubprocessFailed,
    VirtualenvFailed,
    InstallRequiresFailed,
    IoError,
    UnsupportedHook,
    MissingArtifact,
};

class BuildFrontendError : public std::runtime_error {
public:
    BuildFrontendErrorKind kind{BuildFrontendErrorKind::BackendError};
    std::string backend;
    std::string hook;
    std::string stderr_text;
    yv::Hints hints;

    BuildFrontendError(BuildFrontendErrorKind k,
                       std::string message,
                       std::string backend_ = {},
                       std::string hook_ = {},
                       std::string stderr_ = {},
                       yv::Hints hints_ = yv::Hints::none())
        : std::runtime_error(message),
          kind(k),
          backend(std::move(backend_)),
          hook(std::move(hook_)),
          stderr_text(std::move(stderr_)),
          hints(std::move(hints_)) {}

    /// Полное диагностическое сообщение с контекстом бэкенда и stderr.
    std::string format_diagnostic() const;
};

// ============================================================
// BuildBackendConfig — секция [build-system] из pyproject.toml (PEP 518)
// ============================================================

struct BuildBackendConfig {
    /// Сырые PEP 508 строки из `build-system.requires`.
    std::vector<std::string> requires_raw;

    /// Разобранные PEP 508 требования сборки.
    std::vector<yv::Requirement> requires_;

    /// Спецификация бэкенда сборки (модуль или `модуль:объект`).
    /// По умолчанию `setuptools.build_meta:__legacy__` (PEP 517).
    std::string build_backend{"setuptools.build_meta:__legacy__"};

    /// Необязательный путь (относительно корня проекта) с in-tree бэкендом.
    std::optional<std::string> backend_path;

    /// Была ли секция [build-system] явно указана в pyproject.toml.
    bool explicit_section{false};

    /// Существует ли файл pyproject.toml.
    bool has_pyproject_toml{false};

    /// Модуль бэкенда (часть до `:`).
    std::string backend_module() const;

    /// Объект внутри модуля бэкенда (часть после `:`, по умолчанию пусто).
    std::string backend_object() const;

    /// Указывает ли бэкенд на встроенный C++ бэкенд (`uv_build` / `yv_build`).
    bool is_native_backend() const noexcept;

    /// Разобрать `[build-system]` из текста pyproject.toml.
    static std::variant<BuildBackendConfig, BuildFrontendError>
    from_pyproject_toml(std::string_view content);

    /// Прочитать pyproject.toml из каталога проекта (отсутствие файла -> legacy setuptools).
    static std::variant<BuildBackendConfig, BuildFrontendError>
    from_source_dir(const fs::path& source_dir);

    bool operator==(const BuildBackendConfig&) const = default;
};

// ============================================================
// BuildArtifact — результат выполнения хуков сборки
// ============================================================

struct BuildArtifact {
    /// Полный путь к созданному файлу (wheel/sdist) или каталогу `.dist-info`.
    fs::path path;
    /// Имя файла артефакта (например, `pkg-1.0.0-py3-none-any.whl` или `pkg-1.0.0.tar.gz`).
    std::string filename;
    /// Каталог, в котором создан артефакт.
    fs::path directory;
    /// Используемый бэкенд сборки.
    std::string backend;
    /// Был ли задействован нативный C++ быстрый путь (без Python).
    bool native_fast_path{false};
    /// Диагностический вывод stderr бэкенда (если был получен).
    std::string backend_stderr;
};

// ============================================================
// BuildFrontendOptions — параметры запуска фронтенда сборки
// ============================================================

struct BuildFrontendOptions {
    /// Интерпретатор Python, используемый для сборки (и как база для изоляции).
    std::string python_executable{"python3"};

    /// Отключить изоляцию сборки (--no-build-isolation): использовать целевое окружение.
    bool no_build_isolation{false};

    /// Отключить проверку `build-system.requires` и уведомления.
    bool skip_dependency_check{false};

    /// Пользовательские `config_settings` (--config-settings).
    yv::dist::ConfigSettings config_settings;

    /// Таймаут выполнения хука бэкенда в миллисекундах (0 = без таймаута).
    int timeout_ms{0};

    /// Максимальный объём захватываемого диагностического вывода.
    std::size_t max_stderr_bytes{1024 * 1024};

    /// Каталог кэша (для временных окружений сборки, если задан).
    std::optional<fs::path> cache_dir;
};

} // namespace yv::build_frontend
