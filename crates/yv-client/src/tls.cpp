// yv-client/tls.cpp: реализация конфигурации TLS и применения SSL-опций libcurl.

#include "yv/client/tls.hpp"

#include "yv/static.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <cstdlib>
#include <filesystem>

#include <curl/curl.h>

namespace yv::client {

namespace fs = std::filesystem;

namespace {

std::string_view trim_sv(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

std::vector<std::string_view> split_csv(std::string_view s) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    while (start <= s.size()) {
        auto pos = s.find(',', start);
        auto part = (pos == std::string_view::npos) ? s.substr(start) : s.substr(start, pos - start);
        part = trim_sv(part);
        if (!part.empty()) out.push_back(part);
        if (pos == std::string_view::npos) break;
        start = pos + 1;
    }
    return out;
}

bool env_truthy(std::string_view name) {
    const char* v = std::getenv(std::string(name).c_str());
    if (!v) return false;
    std::string_view sv = trim_sv(v);
    return sv == "1" || sv == "true" || sv == "TRUE" || sv == "True" || sv == "yes" || sv == "on";
}

} // namespace

TlsConfig TlsConfig::from_env() {
    TlsConfig cfg;
    // YV_NATIVE_TLS / UV_NATIVE_TLS
    if (auto v = yv::statics::get_env_with_yv_fallback("UV_NATIVE_TLS", "YV_NATIVE_TLS")) {
        std::string_view sv = trim_sv(*v);
        cfg.native_tls = (sv == "1" || sv == "true" || sv == "TRUE" || sv == "yes");
    }

    // Пользовательский CA-бандл
    if (auto v = yv::statics::get_env_with_yv_fallback("UV_SSL_CERT_FILE", "YV_SSL_CERT_FILE")) {
        std::string_view sv = trim_sv(*v);
        if (!sv.empty()) cfg.ca_bundle_path = fs::path(std::string(sv));
    } else if (const char* ssl_cert = std::getenv("SSL_CERT_FILE")) {
        std::string_view sv = trim_sv(ssl_cert);
        if (!sv.empty() && fs::exists(fs::path(std::string(sv)))) {
            cfg.ca_bundle_path = fs::path(std::string(sv));
        }
    }

    // Клиентский сертификат mTLS (UV_CLIENT_CERT)
    if (auto v = yv::statics::get_env_with_yv_fallback("UV_CLIENT_CERT", "YV_CLIENT_CERT")) {
        std::string_view sv = trim_sv(*v);
        if (!sv.empty()) cfg.client_identity = fs::path(std::string(sv));
    }

    // Недоверенные хосты (UV_INSECURE_HOST / UV_INSECURE_HOSTS)
    auto add_hosts = [&](std::string_view raw) {
        for (auto part : split_csv(raw)) {
            try {
                cfg.insecure_hosts.push_back(yv::configuration::TrustedHost::parse(part));
            } catch (...) {
                // Игнорируем некорректные записи в переменной окружения
            }
        }
    };
    if (auto v = yv::statics::get_env_with_yv_fallback("UV_INSECURE_HOST", "YV_INSECURE_HOST")) {
        add_hosts(*v);
    }
    if (const char* v2 = std::getenv("UV_INSECURE_HOSTS")) {
        add_hosts(v2);
    }

    cfg.allow_insecure = !cfg.insecure_hosts.empty() || env_truthy("UV_ALLOW_INSECURE");
    return cfg;
}

std::optional<fs::path> TlsConfig::find_default_ca_bundle() {
#if defined(__APPLE__)
    constexpr const char* candidates[] = {
        "/etc/ssl/cert.pem",
        "/opt/homebrew/etc/openssl@3/cert.pem",
        "/usr/local/etc/openssl@3/cert.pem",
    };
#elif defined(_WIN32)
    constexpr const char* candidates[] = {};
#else
    constexpr const char* candidates[] = {
        "/etc/ssl/certs/ca-certificates.crt",
        "/etc/pki/tls/certs/ca-bundle.crt",
        "/etc/ssl/ca-bundle.pem",
        "/etc/pki/tls/cacert.pem",
        "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
        "/etc/ssl/cert.pem",
    };
#endif
    std::error_code ec;
    for (const char* candidate : candidates) {
        fs::path p(candidate);
        if (fs::exists(p, ec) && !ec) {
            return p;
        }
    }
    return std::nullopt;
}

bool TlsConfig::is_trusted_host(const yv::DisplaySafeUrl& url) const {
    for (const auto& host : insecure_hosts) {
        if (host.matches(url)) {
            return true;
        }
    }
    return false;
}

bool TlsConfig::is_trusted_host(std::string_view url) const {
    if (insecure_hosts.empty()) return false;
    try {
        auto parsed = yv::DisplaySafeUrl::parse(url);
        return is_trusted_host(parsed);
    } catch (...) {
        return false;
    }
}

std::optional<std::string> TlsConfig::read_identity_pem(const fs::path& path) {
    std::error_code ec;
    if (!fs::exists(path, ec) || ec) return std::nullopt;
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return content;
}

bool TlsConfig::apply_to_curl(CURL* curl,
                              const yv::DisplaySafeUrl& url,
                              std::vector<std::string>* keep_strings) const {
    if (!curl) return false;

    std::vector<std::string> local_strings;
    auto& store = keep_strings ? *keep_strings : local_strings;
    store.reserve(store.size() + 4);

    // URL разрешён как insecure (--trusted-host / UV_INSECURE_HOST)
    if (is_trusted_host(url)) {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
        return true;
    }

    // Стандартная строгая проверка TLS
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);

    // Бандл CA
    if (ca_bundle_path.has_value()) {
        store.push_back(ca_bundle_path->string());
        curl_easy_setopt(curl, CURLOPT_CAINFO, store.back().c_str());
    } else if (!native_tls) {
        if (auto bundle = find_default_ca_bundle()) {
            store.push_back(bundle->string());
            curl_easy_setopt(curl, CURLOPT_CAINFO, store.back().c_str());
        }
    }

    // Клиентский сертификат mTLS
    if (client_identity.has_value()) {
        store.push_back(client_identity->string());
        curl_easy_setopt(curl, CURLOPT_SSLCERT, store.back().c_str());
    }

    return true;
}

} // namespace yv::client
