#pragma once

// yv-client/linehaul.hpp: телеметрия PyPI (Linehaul / X-PyPI-LI... заголовки),
// Connectivity (офлайн-режим и проверка доступности) и транспортный BaseClient на libcurl.

#include "yv/auth.hpp"
#include "yv/client/retry.hpp"
#include "yv/client/tls.hpp"
#include "yv/redacted.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv::client {

// ============================================================
// Linehaul — заголовки телеметрии PyPI (порт uv-client/src/linehaul.rs)
// ============================================================

struct Linehaul {
    std::string install_id;
    std::string system_os;
    std::string system_arch;
    std::string system_release;
    std::string implementation_name;
    std::string implementation_version;
    std::string python_version;
    std::string installer_name;      // "uv" / "yv"
    std::string installer_version;
    std::string ci_info;             // "github" / "false" и т.д.
    std::string distro_info;

    /// Создать Linehaul из переменных окружения (UV_INSTALLER / CI и т.п.).
    static Linehaul from_env();

    /// Преобразовать в HTTP-заголовки `X-PyPI-LI-*`.
    std::map<std::string, std::string> to_headers() const;

    /// Значение заголовка `X-PyPI-LI-install-id` (постоянный идентификатор установки).
    static std::optional<std::string> cached_install_id();
};

// ============================================================
// Connectivity — проверка офлайн-режима и доступности URL
// ============================================================

class Connectivity {
public:
    /// Проверить, включён ли принудительный офлайн-режим (`UV_OFFLINE` / `is_offline`).
    static bool is_offline();

    /// Проверить доступность URL с заданным таймаутом.
    static bool check_url(const std::string& url,
                          std::chrono::seconds timeout = std::chrono::seconds(10));

    /// Проверить доступность PyPI (`https://pypi.org/simple/`).
    static bool check_pypi(std::chrono::seconds timeout = std::chrono::seconds(10));
};

// ============================================================
// HttpResponse / HttpRequest — транспортные структуры
// ============================================================

struct HttpRequest {
    std::string url;
    std::string method{"GET"};
    /// Дополнительные заголовки (имя -> значение).
    std::map<std::string, std::string> headers;
    /// Тело запроса (для PUT/POST).
    std::optional<std::string> body;
    /// Диапазон байт для Range-запроса (`Range: bytes=start-end`).
    std::optional<std::pair<uint64_t, std::optional<uint64_t>>> range;
    /// Ограничение размера ответа в байтах (защита от слишком больших ответов).
    std::optional<uint64_t> max_response_bytes;
    /// Если задано — скачивать тело прямо в этот файл (atomic).
    std::optional<std::string> output_path;
    /// Колбэк прогресса (скачано байт, всего байт, 0 если неизвестно).
    std::function<void(uint64_t, uint64_t)> progress;
    /// Таймаут соединения.
    std::chrono::seconds connect_timeout{DEFAULT_CONNECT_TIMEOUT};
    /// Таймаут чтения.
    std::chrono::seconds read_timeout{DEFAULT_READ_TIMEOUT};
};

struct HttpResponse {
    std::string url;           // итоговый URL после перенаправлений
    int status_code{0};
    std::map<std::string, std::string> headers;  // имена в нижнем регистре
    std::string body;
    std::string effective_url;

    /// Получить значение заголовка без учёта регистра.
    std::optional<std::string> header(std::string_view name) const;

    bool is_success() const noexcept { return status_code >= 200 && status_code < 300; }
    bool is_not_modified() const noexcept { return status_code == 304; }
};

// ============================================================
// HttpError — ошибка выполнения HTTP-запроса
// ============================================================

struct HttpError : public std::runtime_error {
    enum class Kind : uint8_t {
        Transport,      // ошибка соединения / DNS / TLS / таймаут
        HttpStatus,     // неожиданный HTTP-статус
        Offline,        // запрос запрещён в офлайн-режиме
        TooLarge,       // превышен max_response_bytes
        Auth,           // ошибка аутентификации 401/403 после повторной попытки
        Io,             // ошибка записи в файл
    };

    Kind kind{Kind::Transport};
    int curl_code{0};
    int status_code{0};
    std::string url;

    HttpError(Kind k, const std::string& msg, int ccode = 0, int scode = 0, std::string u = {})
        : std::runtime_error(msg),
          kind(k),
          curl_code(ccode),
          status_code(scode),
          url(std::move(u)) {}
};

// ============================================================
// BaseClient — исполнение HTTP-запросов через libcurl с TLS, Auth и Retry
// ============================================================

struct BaseClientOptions {
    TlsConfig tls;
    RetryPolicy retry;
    std::optional<yv::auth::AuthMiddleware> auth;
    Linehaul linehaul;
    bool include_linehaul{true};
    uint32_t max_redirects{DEFAULT_MAX_REDIRECTS};
    /// Прокси-URL (HTTP_PROXY / HTTPS_PROXY / UV_PROXY).
    std::optional<std::string> proxy_url;
    /// Пользовательский User-Agent.
    std::string user_agent{"yv/0.14.0"};
};

class BaseClient {
public:
    explicit BaseClient(BaseClientOptions options = {});

    /// Выполнить запрос с учётом TLS, аутентификации (включая 401/403 retry) и RetryPolicy.
    /// В офлайн-режиме не делает сетевых запросов и выбрасывает HttpError::Kind::Offline.
    HttpResponse execute(const HttpRequest& request) const;

    /// Выполнить запрос без повторов (одна попытка).
    HttpResponse execute_once(const HttpRequest& request) const;

    /// Доступ к опциям клиента.
    const BaseClientOptions& options() const noexcept { return options_; }
    BaseClientOptions& options() noexcept { return options_; }

    /// Удобный GET-запрос с дополнительными заголовками.
    HttpResponse get(const std::string& url,
                     const std::map<std::string, std::string>& extra_headers = {}) const;

private:
    mutable BaseClientOptions options_;
};

} // namespace yv::client
