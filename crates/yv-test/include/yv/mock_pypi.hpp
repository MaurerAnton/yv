#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "yv/wheel_builder.hpp"

namespace httplib {
class Server;
}

namespace yv::test_util {

// ============================================================
// Записи для журнала запросов и mock-загрузок Warehouse
// ============================================================

/// Запись о входящем HTTP-запросе к MockPyPIServer.
struct MockRecordedRequest {
    std::string method;
    std::string path;   // без query-строки
    std::string target; // исходный path + query
    std::map<std::string, std::string> headers; // имена заголовков в нижнем регистре
    std::string body;
    int response_status{0};
    std::size_t response_bytes{0};

    std::optional<std::string> header(std::string_view name) const;
};

/// Файл, полученный mock-сервером в multipart-запросе POST /legacy/.
struct MockUploadedFile {
    std::string field_name;
    std::string filename;
    std::string content_type;
    std::vector<std::uint8_t> bytes;
};

/// Захваченная попытка публикации на mock Warehouse endpoint (POST /legacy/).
struct MockUploadCapture {
    std::string path;
    std::map<std::string, std::string> headers; // в нижнем регистре
    std::map<std::string, std::string> fields;
    std::map<std::string, std::vector<std::string>> multi_fields;
    std::map<std::string, MockUploadedFile> files;
    std::string raw_body;

    std::optional<std::string> field(std::string_view name) const;
    std::optional<std::string> header(std::string_view name) const;
};

/// Описание распределения (wheel или sdist) в mock-индексе.
struct MockDistributionFile {
    std::string filename;
    std::string package_name; // нормализованное имя пакета
    std::string version;
    std::vector<std::uint8_t> bytes;
    std::optional<std::string> requires_python;
    bool yanked{false};
    std::string yanked_reason;
    bool has_metadata{false};
    std::vector<std::uint8_t> metadata_bytes;
    std::optional<std::string> upload_time_iso_8601;

    bool is_sdist() const noexcept;
    std::string sha256_hex() const;
    std::string metadata_sha256_hex() const;
};

// ============================================================
// MockPyPIServer — встроенный HTTP-сервер PyPI/PEP 503/PEP 691/legacy upload
// ============================================================

/// In-process mock PyPI index на 127.0.0.1:<ephemeral>, работающий в фоновом потоке.
/// Поддерживает:
///   - PEP 503 HTML (/simple/<pkg>/) и PEP 691 JSON (Accept: application/vnd.pypi.simple.v1+json)
///   - Sidecar-метаданные (.metadata) и data-requires-python / data-dist-info-metadata / data-yanked
///   - HTTP Range (206 Partial Content, Accept-Ranges: bytes, Content-Range)
///   - ETag / If-None-Match -> 304 Not Modified
///   - Basic и Bearer авторизацию (401)
///   - Имитацию временных ошибок (500/429/503) для тестирования retry
///   - PyPI JSON API (/pypi/<pkg>/json и /pypi/<pkg>/<ver>/json)
///   - Mock Warehouse upload (POST /legacy/) с разбором multipart/form-data
///   - Полный журнал запросов requests()
class MockPyPIServer {
public:
    MockPyPIServer();
    ~MockPyPIServer();

    MockPyPIServer(const MockPyPIServer&) = delete;
    MockPyPIServer& operator=(const MockPyPIServer&) = delete;

    // --- Жизненный цикл и адресация ---
    int port() const noexcept { return port_; }
    /// Базовый URL: http://127.0.0.1:<port>
    std::string url() const;
    /// URL simple-индекса пакета: http://127.0.0.1:<port>/simple/<normalized>/
    std::string simple_url(const std::string& pkg) const;
    /// URL файла: http://127.0.0.1:<port>/files/<filename>
    std::string file_url(const std::string& filename) const;
    /// URL PyPI JSON API: /pypi/<pkg>/json или /pypi/<pkg>/<version>/json
    std::string pypi_json_url(const std::string& pkg, const std::string& version = "") const;

    /// Остановить сервер и дождаться завершения фонового потока (идемпотентно).
    void stop();

    // --- Регистрация пакетов и файлов ---
    /// Зарегистрировать пакет с необязательным summary.
    void add_package(const std::string& name, const std::string& summary = "");

    /// Добавить wheel с автоматическим именем <normalized>-<version>-py3-none-any.whl.
    void add_wheel(const std::string& pkg, const std::string& version,
                   const std::vector<std::uint8_t>& wheel_bytes,
                   std::optional<std::string> requires_python = std::nullopt, bool yanked = false,
                   std::optional<std::vector<std::uint8_t>> metadata_bytes = std::nullopt);

    /// Добавить wheel с явно заданным именем файла.
    void add_wheel_file(const std::string& pkg, const std::string& version,
                        const std::string& filename,
                        const std::vector<std::uint8_t>& wheel_bytes,
                        std::optional<std::string> requires_python = std::nullopt,
                        bool yanked = false, std::string yanked_reason = "",
                        std::optional<std::vector<std::uint8_t>> metadata_bytes = std::nullopt);

    /// Добавить wheel из WheelBuilder (имя файла берётся из builder.wheel_filename(),
    /// а sidecar-метаданные автогенерируются из builder.build_metadata()).
    void
    add_wheel(const WheelBuilder& builder,
              std::optional<std::string> requires_python = std::nullopt, bool yanked = false,
              std::optional<std::vector<std::uint8_t>> metadata_bytes = std::nullopt);

    /// Добавить sdist с автоматическим именем <normalized>-<version>.tar.gz.
    void add_sdist(const std::string& pkg, const std::string& version,
                   const std::vector<std::uint8_t>& sdist_bytes,
                   std::optional<std::string> requires_python = std::nullopt, bool yanked = false,
                   std::optional<std::vector<std::uint8_t>> metadata_bytes = std::nullopt);

    /// Добавить sdist с явно заданным именем файла.
    void add_sdist_file(const std::string& pkg, const std::string& version,
                        const std::string& filename,
                        const std::vector<std::uint8_t>& sdist_bytes,
                        std::optional<std::string> requires_python = std::nullopt,
                        bool yanked = false, std::string yanked_reason = "",
                        std::optional<std::vector<std::uint8_t>> metadata_bytes = std::nullopt);

    /// Добавить sdist из SdistBuilder (автогенерирует sidecar-метаданные PKG-INFO).
    void
    add_sdist(const SdistBuilder& builder,
              std::optional<std::string> requires_python = std::nullopt, bool yanked = false,
              std::optional<std::vector<std::uint8_t>> metadata_bytes = std::nullopt);

    /// Добавить произвольный файл в /files/<filename> (для негативных тестов).
    void add_extra_file(const std::string& filename, const std::vector<std::uint8_t>& bytes);

    /// Пометить конкретный файл как yanked с причиной.
    void set_yanked(const std::string& filename, bool yanked, const std::string& reason = "");

    /// Очистить всё состояние сервера (пакеты, файлы, загрузки, запросы, сбои, авторизацию).
    void clear();

    // --- Авторизация ---
    /// Включить требование HTTP Basic auth.
    void set_auth_basic(std::string username, std::string password);
    /// Включить требование Bearer token auth.
    void set_auth_bearer(std::string token);
    /// Отключить проверку авторизации.
    void clear_auth();
    /// Тонкая настройка областей, где требуется авторизация (по умолчанию везде true).
    void set_auth_scopes(bool simple, bool files, bool pypi_json, bool upload);

    // --- Имитация сбоев (retry-тесты) ---
    /// Добавить правило: следующие count запросов, чей путь совпадает с regex pattern,
    /// завершатся кодом status_code (например, 500, 429, 503).
    void add_transient_failure(int status_code, int count, const std::string& pattern = ".*",
                               std::string body = "simulated transient error");
    /// Задать последовательность статусов сбоев для пути pattern.
    void set_failure_sequence(const std::vector<int>& statuses, const std::string& pattern = ".*");
    /// Установить заголовок Retry-After для ответов 429/503.
    void set_retry_after(std::string value);

    // --- Журнал запросов и захваченных загрузок ---
    std::vector<MockRecordedRequest> requests() const;
    void clear_requests();
    std::size_t request_count() const;
    std::size_t request_count(std::string_view method, std::string_view path_prefix) const;

    std::vector<MockUploadCapture> uploads() const;
    void clear_uploads();

private:
    struct State;

    /// Зарегистрировать обработчики маршрутов на httplib::Server.
    void setup_routes();

    int port_{0};
    std::unique_ptr<httplib::Server> server_;
    std::thread thread_;
    std::atomic<bool> stopped_{false};
    std::unique_ptr<State> state_;
};

} // namespace yv::test_util
