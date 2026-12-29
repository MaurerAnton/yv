#pragma once

// yv-client/tls.hpp: конфигурация TLS, CA-сертификаты, доверенные хосты (insecure)
// и применение SSL-опций к дескриптору libcurl (порт uv-client/src/tls.rs + base_client.rs).

#include "yv/configuration/groups_extras.hpp"
#include "yv/redacted.hpp"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

typedef void CURL;

namespace yv::client {

// ============================================================
// Certificates — источник сертификатов (uv-client/tls.rs)
// ============================================================

struct Certificates {
    /// Дополнительные PEM-сертификаты в памяти.
    std::vector<std::string> pem_certificates;
    /// Дополнительные PEM-ключи клиента и сертификаты для mTLS.
    std::optional<std::filesystem::path> identity;
};

// ============================================================
// TlsConfig — настройки транспортного уровня
// ============================================================

struct TlsConfig {
    /// Использовать системное хранилище корневых сертификатов (UV_NATIVE_TLS).
    bool native_tls{false};

    /// Использовать встроенные веб-PKI корни (по умолчанию false, но поддерживается).
    bool system_certs{true};

    /// Пользовательский путь к CA-бандлу (SSL_CERT_FILE / UV_SSL_CERT_FILE).
    std::optional<std::filesystem::path> ca_bundle_path;

    /// Дополнительные PEM-сертификаты.
    std::vector<std::string> custom_pem_certificates;

    /// Путь к клиентскому сертификату/ключу (mTLS).
    std::optional<std::filesystem::path> client_identity;

    /// Список хостов, для которых отключена проверка TLS (--trusted-host / UV_INSECURE_HOST).
    std::vector<yv::configuration::TrustedHost> insecure_hosts;

    /// Разрешать ли LD_PRELOAD / сборочные параметры игнорирования TLS.
    bool allow_insecure{false};

    /// Построить конфигурацию из переменных окружения
    /// (UV_NATIVE_TLS, SSL_CERT_FILE, UV_SSL_CERT_FILE, UV_INSECURE_HOST, UV_CLIENT_CERT).
    static TlsConfig from_env();

    /// Найти системный путь к CA-бандлу (Linux/macOS/BSD по стандартным путям).
    static std::optional<std::filesystem::path> find_default_ca_bundle();

    /// Проверить, подходит ли URL под список insecure_hosts.
    bool is_trusted_host(const yv::DisplaySafeUrl& url) const;

    /// Проверить, подходит ли URL под список insecure_hosts (по строке URL).
    bool is_trusted_host(std::string_view url) const;

    /// Применить настройки TLS к дескриптору libcurl.
    /// Строки CA-бандла / сертификата добавляются в `keep_strings` (должны жить до `curl_easy_perform`).
    /// Возвращает `true` при успехе.
    bool apply_to_curl(CURL* curl,
                       const yv::DisplaySafeUrl& url,
                       std::vector<std::string>* keep_strings = nullptr) const;

    /// Прочитать PEM-файл клиентского сертификата и ключа (проверка существования).
    static std::optional<std::string> read_identity_pem(const std::filesystem::path& path);
};

} // namespace yv::client
