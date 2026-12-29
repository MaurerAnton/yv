// yv-client/linehaul.cpp: Linehaul-телеметрия PyPI, Connectivity и BaseClient на libcurl.

#include "yv/client/linehaul.hpp"
#include "yv/static.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#include <curl/curl.h>

namespace yv::client {

namespace fs = std::filesystem;

namespace {

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string_view trim_sv(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

void ensure_curl_global_init() {
    static std::once_flag once;
    std::call_once(once, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

std::string generate_uuid4() {
    std::random_device rd;
    uint8_t bytes[16];
    for (int i = 0; i < 16; i += 4) {
        uint32_t v = rd();
        bytes[i] = static_cast<uint8_t>(v & 0xff);
        bytes[i + 1] = static_cast<uint8_t>((v >> 8) & 0xff);
        bytes[i + 2] = static_cast<uint8_t>((v >> 16) & 0xff);
        bytes[i + 3] = static_cast<uint8_t>((v >> 24) & 0xff);
    }
    bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0f) | 0x40);
    bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3f) | 0x80);
    static constexpr const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out.push_back('-');
        out.push_back(hex[(bytes[i] >> 4) & 0x0f]);
        out.push_back(hex[bytes[i] & 0x0f]);
    }
    return out;
}

// Состояние для write callback
struct WriteContext {
    std::string* body_buf{nullptr};
    std::ofstream* file_out{nullptr};
    std::optional<uint64_t> max_bytes;
    uint64_t written{0};
    bool overflow{false};
    bool io_error{false};
    std::function<void(uint64_t, uint64_t)> progress;
};

std::size_t curl_write_cb(char* ptr, std::size_t size, std::size_t nmemb, void* userdata) {
    auto* ctx = static_cast<WriteContext*>(userdata);
    std::size_t total = size * nmemb;
    if (total == 0) return 0;
    if (ctx->max_bytes.has_value() && ctx->written + total > *ctx->max_bytes) {
        ctx->overflow = true;
        return 0;  // прерываем загрузку (CURLE_WRITE_ERROR)
    }
    if (ctx->file_out && ctx->file_out->is_open()) {
        ctx->file_out->write(ptr, static_cast<std::streamsize>(total));
        if (!(*ctx->file_out)) {
            ctx->io_error = true;
            return 0;
        }
    } else if (ctx->body_buf) {
        ctx->body_buf->append(ptr, total);
    }
    ctx->written += total;
    if (ctx->progress) {
        ctx->progress(ctx->written, 0);
    }
    return total;
}

// Состояние для header callback
struct HeaderContext {
    std::map<std::string, std::string>* headers{nullptr};
    std::string* effective_url{nullptr};
};

std::size_t curl_header_cb(char* buffer, std::size_t size, std::size_t nitems, void* userdata) {
    auto* ctx = static_cast<HeaderContext*>(userdata);
    std::size_t total = size * nitems;
    std::string_view line(buffer, total);
    // Убираем завершающие CRLF/LF
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
        line.remove_suffix(1);
    }
    if (line.empty()) return total;

    // Новый блок заголовков (например, при 100 Continue или редиректе) — очищаем старые
    if (line.starts_with("HTTP/")) {
        if (ctx->headers) ctx->headers->clear();
        return total;
    }

    auto colon = line.find(':');
    if (colon != std::string_view::npos && ctx->headers) {
        std::string name = to_lower_ascii(trim_sv(line.substr(0, colon)));
        std::string value(trim_sv(line.substr(colon + 1)));
        auto it = ctx->headers->find(name);
        if (it != ctx->headers->end()) {
            it->second += ", " + value;
        } else {
            (*ctx->headers)[name] = std::move(value);
        }
    }
    return total;
}

} // namespace

// ============================================================
// Linehaul
// ============================================================

Linehaul Linehaul::from_env() {
    Linehaul lh;
    lh.install_id = cached_install_id().value_or(std::string{});
    lh.installer_name = "yv";
    lh.installer_version = "0.14.0";
    lh.python_version = "";
    lh.system_os = "Linux";
    lh.system_arch = "x86_64";
    lh.ci_info = std::getenv("CI") ? "true" : "false";
    return lh;
}

std::map<std::string, std::string> Linehaul::to_headers() const {
    std::map<std::string, std::string> headers;
    if (!install_id.empty()) headers["X-PyPI-LI-install-id"] = install_id;
    if (!system_os.empty()) headers["X-PyPI-LI-system-os"] = system_os;
    if (!system_arch.empty()) headers["X-PyPI-LI-system-arch"] = system_arch;
    if (!system_release.empty()) headers["X-PyPI-LI-system-release"] = system_release;
    if (!implementation_name.empty()) headers["X-PyPI-LI-implementation-name"] = implementation_name;
    if (!implementation_version.empty()) headers["X-PyPI-LI-implementation-version"] = implementation_version;
    if (!python_version.empty()) headers["X-PyPI-LI-python-version"] = python_version;
    if (!installer_name.empty()) headers["X-PyPI-LI-installer"] = installer_name;
    if (!installer_version.empty()) headers["X-PyPI-LI-installer-version"] = installer_version;
    if (!ci_info.empty()) headers["X-PyPI-LI-ci"] = ci_info;
    return headers;
}

std::optional<std::string> Linehaul::cached_install_id() {
    if (const char* v = std::getenv("UV_INSTALL_ID")) {
        if (*v != '\0') return std::string(v);
    }
    static const std::string id = generate_uuid4();
    return id;
}

// ============================================================
// Connectivity
// ============================================================

bool Connectivity::is_offline() {
    // Проверяем UV_OFFLINE (и YV_OFFLINE) — истинные значения "1"/"true"/"yes"/"on"
    for (const char* name : {"UV_OFFLINE", "YV_OFFLINE"}) {
        if (const char* v = std::getenv(name)) {
            std::string s = to_lower_ascii(trim_sv(v));
            if (s == "1" || s == "true" || s == "yes" || s == "on") {
                return true;
            }
        }
    }
    return false;
}

bool Connectivity::check_url(const std::string& url, std::chrono::seconds timeout) {
    if (is_offline()) return false;
    ensure_curl_global_init();
    CURL* curl = curl_easy_init();
    if (!curl) return false;

    WriteContext wc;
    std::string dummy_body;
    wc.body_buf = &dummy_body;
    wc.max_bytes = 1024;  // нам не нужен весь ответ для проверки связности

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_NOBODY, 0L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(timeout.count()));
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeout.count()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &wc);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    if (res == CURLE_OK || res == CURLE_WRITE_ERROR) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    }
    curl_easy_cleanup(curl);
    return (res == CURLE_OK || res == CURLE_WRITE_ERROR) &&
           http_code > 0 && http_code < 500;
}

bool Connectivity::check_pypi(std::chrono::seconds timeout) {
    return check_url("https://pypi.org/simple/", timeout);
}

// ============================================================
// HttpResponse
// ============================================================

std::optional<std::string> HttpResponse::header(std::string_view name) const {
    std::string lname = to_lower_ascii(name);
    for (const auto& [k, v] : headers) {
        if (to_lower_ascii(k) == lname) return v;
    }
    return std::nullopt;
}

// ============================================================
// BaseClient
// ============================================================

BaseClient::BaseClient(BaseClientOptions options) : options_(std::move(options)) {
    ensure_curl_global_init();
    if (options_.linehaul.install_id.empty()) {
        options_.linehaul = Linehaul::from_env();
    }
}

HttpResponse BaseClient::get(const std::string& url,
                             const std::map<std::string, std::string>& extra_headers) const {
    HttpRequest req;
    req.url = url;
    req.method = "GET";
    req.headers = extra_headers;
    return execute(req);
}

HttpResponse BaseClient::execute_once(const HttpRequest& request) const {
    ensure_curl_global_init();
    CURL* curl = curl_easy_init();
    if (!curl) {
        throw HttpError(HttpError::Kind::Transport, "Failed to initialize libcurl", 0, 0, request.url);
    }

    // Разбор URL для применения TLS-политики
    yv::DisplaySafeUrl safe_url = yv::DisplaySafeUrl::parse_relaxed(request.url);

    WriteContext wc;
    std::string body_buf;
    std::ofstream file_out;
    fs::path tmp_output_path;
    if (request.output_path.has_value()) {
        // Атомарная запись во временный файл рядом с целевым
        tmp_output_path = fs::path(*request.output_path);
        tmp_output_path += ".tmp";
        std::error_code ec;
        fs::create_directories(tmp_output_path.parent_path(), ec);
        file_out.open(tmp_output_path, std::ios::binary | std::ios::trunc);
        if (!file_out) {
            curl_easy_cleanup(curl);
            throw HttpError(HttpError::Kind::Io,
                            "Failed to open output file for download: " + tmp_output_path.string(),
                            0, 0, request.url);
        }
        wc.file_out = &file_out;
    } else {
        wc.body_buf = &body_buf;
    }
    wc.max_bytes = request.max_response_bytes;
    wc.progress = request.progress;

    std::map<std::string, std::string> resp_headers;
    HeaderContext hc;
    hc.headers = &resp_headers;

    // Строки, которые должны жить до curl_easy_perform
    std::vector<std::string> keep_strings;
    keep_strings.reserve(64);

    curl_easy_setopt(curl, CURLOPT_URL, request.url.c_str());
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, static_cast<long>(options_.max_redirects));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(request.connect_timeout.count()));
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(request.read_timeout.count()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &wc);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, curl_header_cb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &hc);
    // Автоматическая распаковка gzip/deflate
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");

    // Прокси
    if (options_.proxy_url.has_value()) {
        keep_strings.push_back(*options_.proxy_url);
        curl_easy_setopt(curl, CURLOPT_PROXY, keep_strings.back().c_str());
    }

    // Метод запроса
    if (request.method == "HEAD") {
        curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    } else if (request.method == "PUT") {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
    } else if (request.method == "POST") {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "POST");
    } else if (request.method == "DELETE") {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "DELETE");
    }

    // Тело запроса (PUT/POST)
    if (request.body.has_value()) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, request.body->data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.body->size()));
    }

    // Range-заголовок
    if (request.range.has_value()) {
        std::string range_str = std::to_string(request.range->first) + "-";
        if (request.range->second.has_value()) {
            range_str += std::to_string(*request.range->second);
        }
        keep_strings.push_back(range_str);
        curl_easy_setopt(curl, CURLOPT_RANGE, keep_strings.back().c_str());
    }

    // TLS-настройки
    options_.tls.apply_to_curl(curl, safe_url, &keep_strings);

    // Сборка заголовков запроса
    struct curl_slist* hdr_list = nullptr;
    auto add_header = [&](std::string name, std::string value) {
        keep_strings.push_back(std::move(name) + ": " + std::move(value));
        hdr_list = curl_slist_append(hdr_list, keep_strings.back().c_str());
    };

    if (!options_.user_agent.empty()) {
        add_header("User-Agent", options_.user_agent);
    }
    if (options_.include_linehaul) {
        for (const auto& [k, v] : options_.linehaul.to_headers()) {
            add_header(k, v);
        }
    }
    for (const auto& [k, v] : request.headers) {
        add_header(k, v);
    }

    // Аутентификация через AuthMiddleware
    if (options_.auth.has_value()) {
        yv::auth::AuthRequest auth_req;
        auth_req.url = request.url;
        auth_req.method = request.method;
        auth_req.headers = request.headers;
        auto outcome = options_.auth->prepare_request(auth_req);
        if (outcome.authenticated) {
            // Если AuthMiddleware применил Authorization, добавляем, если ещё не задан вручную
            bool has_auth = false;
            for (const auto& [k, _] : request.headers) {
                if (to_lower_ascii(k) == "authorization") has_auth = true;
            }
            if (!has_auth) {
                if (auto hdr = yv::auth::find_header(outcome.request.headers, "Authorization")) {
                    add_header("Authorization", *hdr);
                }
            }
        }
    }

    if (hdr_list) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdr_list);
    }

    CURLcode res = curl_easy_perform(curl);

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    char* eff_url_ptr = nullptr;
    curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &eff_url_ptr);
    std::string effective_url = (eff_url_ptr && *eff_url_ptr) ? std::string(eff_url_ptr) : request.url;

    if (hdr_list) curl_slist_free_all(hdr_list);
    curl_easy_cleanup(curl);

    if (file_out.is_open()) file_out.close();

    // Обработка превышения максимального размера
    if (wc.overflow) {
        if (!tmp_output_path.empty()) {
            std::error_code ec;
            fs::remove(tmp_output_path, ec);
        }
        throw HttpError(HttpError::Kind::TooLarge,
                        "Response exceeded maximum allowed size",
                        0, static_cast<int>(http_code), request.url);
    }
    if (wc.io_error) {
        if (!tmp_output_path.empty()) {
            std::error_code ec;
            fs::remove(tmp_output_path, ec);
        }
        throw HttpError(HttpError::Kind::Io,
                        "Failed writing downloaded data to disk",
                        0, static_cast<int>(http_code), request.url);
    }

    if (res != CURLE_OK) {
        if (!tmp_output_path.empty()) {
            std::error_code ec;
            fs::remove(tmp_output_path, ec);
        }
        throw HttpError(HttpError::Kind::Transport,
                        std::string("curl error: ") + curl_easy_strerror(res),
                        static_cast<int>(res), static_cast<int>(http_code), request.url);
    }

    // Атомарное перемещение скачанного файла только при успешном статусе 2xx
    if (!tmp_output_path.empty()) {
        if (http_code >= 200 && http_code < 300) {
            std::error_code ec;
            fs::rename(tmp_output_path, fs::path(*request.output_path), ec);
            if (ec) {
                fs::remove(tmp_output_path, ec);
                throw HttpError(HttpError::Kind::Io,
                                "Failed to rename downloaded temp file to destination",
                                0, static_cast<int>(http_code), request.url);
            }
        } else {
            std::error_code ec;
            fs::remove(tmp_output_path, ec);
        }
    }

    HttpResponse resp;
    resp.url = request.url;
    resp.effective_url = std::move(effective_url);
    resp.status_code = static_cast<int>(http_code);
    resp.headers = std::move(resp_headers);
    resp.body = std::move(body_buf);
    return resp;
}

HttpResponse BaseClient::execute(const HttpRequest& request) const {
    if (Connectivity::is_offline()) {
        throw HttpError(HttpError::Kind::Offline,
                        "Network requests are disabled in offline mode (`UV_OFFLINE`)",
                        0, 0, request.url);
    }

    // State for retries
    uint32_t attempt = 0;
    HttpRequest current_req = request;
    bool auth_retried = false;
    HttpError last_err(HttpError::Kind::Transport, "unreachable");

    while (true) {
        try {
            HttpResponse resp = execute_once(current_req);

            // Обработка 401/403 через AuthMiddleware (одна повторная попытка)
            if (options_.auth.has_value() &&
                RetryPolicy::is_auth_error(resp.status_code) &&
                !auth_retried) {
                yv::auth::AuthRequest orig;
                orig.url = current_req.url;
                orig.method = current_req.method;
                orig.headers = current_req.headers;
                if (auto retry_req = options_.auth->handle_auth_failure(orig, resp.status_code)) {
                    auth_retried = true;
                    current_req.headers = retry_req->headers;
                    continue;
                }
            }

            // Проверка на повторяемый статус
            std::string retry_after_hdr = resp.header("retry-after").value_or("");
            if (options_.retry.for_response(resp.status_code, current_req.method, retry_after_hdr) ==
                    RetryDecision::Retry &&
                attempt < options_.retry.max_retries) {
                ++attempt;
                std::optional<std::chrono::milliseconds> ra;
                if (!retry_after_hdr.empty()) {
                    ra = parse_retry_after(retry_after_hdr);
                }
                auto delay = options_.retry.backoff_delay(attempt, ra);
                std::this_thread::sleep_for(delay);
                continue;
            }

            return resp;
        } catch (const HttpError& err) {
            last_err = err;
            bool retryable = (err.kind == HttpError::Kind::Transport) &&
                             options_.retry.for_transport_error(err.curl_code, current_req.method) ==
                                 RetryDecision::Retry &&
                             attempt < options_.retry.max_retries;
            if (!retryable) {
                throw;
            }
            ++attempt;
            auto delay = options_.retry.backoff_delay(attempt);
            std::this_thread::sleep_for(delay);
        }
    }
}

} // namespace yv::client
