// yv-bin-install: реализация загрузки и установки автономных бинарников (порт uv-bin-install 0.14.0)
// Использует libcurl, yv-extract, yv-cache, yv-platform и yv-fs (без внешних shell-команд).

#include "yv/bin_install.hpp"

#include "yv/fs.hpp"
#include "yv/version.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <curl/curl.h>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <thread>

namespace yv::bin_install {

namespace fs = std::filesystem;

// ============================================================
// Внутренние утилиты
// ============================================================

namespace {

std::string to_lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

std::string trim_ascii(std::string_view s) {
    std::size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    std::size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return std::string(s.substr(start, end - start));
}

/// Нормализовать префикс sha256 ("sha256:..." -> hex в нижнем регистре).
std::string normalize_sha256_hex(std::string_view expected) {
    std::string s(trim_ascii(expected));
    const std::string prefix = "sha256:";
    if (s.size() > prefix.size()) {
        std::string head = to_lower_ascii(std::string_view(s).substr(0, prefix.size()));
        if (head == prefix) {
            s.erase(0, prefix.size());
        }
    }
    return to_lower_ascii(trim_ascii(s));
}

/// Сравнить две ISO-8601 метки времени в UTC (YYYY-MM-DDTHH:MM:SSZ).
/// Для канонического формата лексикографическое сравнение совпадает с хронологическим.
std::optional<std::string> normalize_iso8601(std::string_view ts) {
    std::string s(trim_ascii(ts));
    if (s.size() < 19) {
        return std::nullopt;
    }
    // Проверка формата YYYY-MM-DDTHH:MM:SS
    if (!(std::isdigit(static_cast<unsigned char>(s[0])) &&
          std::isdigit(static_cast<unsigned char>(s[1])) &&
          std::isdigit(static_cast<unsigned char>(s[2])) &&
          std::isdigit(static_cast<unsigned char>(s[3])) &&
          s[4] == '-' && s[7] == '-' && (s[10] == 'T' || s[10] == 't' || s[10] == ' ') &&
          s[13] == ':' && s[16] == ':')) {
        return std::nullopt;
    }
    s[10] = 'T';
    return s;
}

/// Инициализация libcurl один раз на процесс.
void ensure_curl_global_init() {
    static std::once_flag flag;
    std::call_once(flag, [] {
        curl_global_init(CURL_GLOBAL_DEFAULT);
    });
}

struct CurlWriteContext {
    fs::path dest_file;
    FILE* fp{nullptr};
    std::string* mem_buf{nullptr};
    uint64_t bytes_written{0};
};

size_t curl_file_write_cb(void* contents, size_t size, size_t nmemb, void* userp) {
    auto* ctx = static_cast<CurlWriteContext*>(userp);
    size_t total = size * nmemb;
    if (total == 0) {
        return 0;
    }
    if (ctx->fp) {
        size_t written = std::fwrite(contents, 1, total, ctx->fp);
        ctx->bytes_written += written;
        return written;
    }
    if (ctx->mem_buf) {
        ctx->mem_buf->append(static_cast<const char*>(contents), total);
        ctx->bytes_written += total;
        return total;
    }
    return 0;
}

CURLcode perform_curl_get(std::string_view url,
                          CurlWriteContext& write_ctx,
                          long timeout_secs,
                          bool fail_on_http_error,
                          long* http_status_out,
                          std::string* curl_error_out) {
    ensure_curl_global_init();
    CURL* curl = curl_easy_init();
    if (!curl) {
        if (curl_error_out) {
            *curl_error_out = "Failed to initialize libcurl handle";
        }
        return CURLE_FAILED_INIT;
    }

    std::string url_str(url);
    std::string ua = std::string("yv/") + yv::version();
    curl_easy_setopt(curl, CURLOPT_URL, url_str.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &write_ctx);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, ua.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_secs > 0 ? timeout_secs : 300L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, fail_on_http_error ? 1L : 0L);
#ifdef CURLOPT_PROTOCOLS_STR
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
#endif

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    if (http_status_out) {
        *http_status_out = http_code;
    }
    if (res != CURLE_OK && curl_error_out) {
        *curl_error_out = curl_easy_strerror(res);
    }
    curl_easy_cleanup(curl);
    return res;
}

/// Вариант загрузки через libcurl в файл с защитой от перезаписи при ошибке.
struct MaybeFileUrl {
    bool is_file{false};
    fs::path path;
};

MaybeFileUrl parse_file_url(std::string_view url) {
    if (url.rfind("file://", 0) == 0) {
        std::string raw(url.substr(7));
        // Простейший percent-decoding для локальных путей
        std::string decoded;
        decoded.reserve(raw.size());
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '%' && i + 2 < raw.size() &&
                std::isxdigit(static_cast<unsigned char>(raw[i + 1])) &&
                std::isxdigit(static_cast<unsigned char>(raw[i + 2]))) {
                auto hex_val = [](char c) -> int {
                    if (c >= '0' && c <= '9') return c - '0';
                    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                    return 0;
                };
                decoded.push_back(static_cast<char>((hex_val(raw[i + 1]) << 4) | hex_val(raw[i + 2])));
                i += 2;
            } else {
                decoded.push_back(raw[i]);
            }
        }
        return MaybeFileUrl{true, fs::path(decoded)};
    }
    return MaybeFileUrl{false, {}};
}

/// Проверка, является ли платформа Windows.
ArchiveFormat default_format_for_platform(const yv::platform::Platform& p) {
    return p.os.is_windows() ? ArchiveFormat::Zip : ArchiveFormat::TarGz;
}

/// Разбор JSON-строки с поддержкой escape-последовательностей и Unicode \uXXXX.
bool parse_json_string(std::string_view s, std::size_t& pos, std::string& out) {
    if (pos >= s.size() || s[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < s.size()) {
        char c = s[pos++];
        if (c == '"') return true;
        if (c == '\\') {
            if (pos >= s.size()) return false;
            char esc = s[pos++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (pos + 4 > s.size()) return false;
                    uint32_t cp = 0;
                    for (int i = 0; i < 4; ++i) {
                        char h = s[pos + i];
                        cp <<= 4;
                        if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
                        else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(h - 'A' + 10);
                        else return false;
                    }
                    pos += 4;
                    if (cp < 0x80) {
                        out.push_back(static_cast<char>(cp));
                    } else if (cp < 0x800) {
                        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else {
                        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                    break;
                }
                default:
                    return false;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

void skip_ws(std::string_view s, std::size_t& pos) {
    while (pos < s.size() &&
           (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r')) {
        ++pos;
    }
}

/// Пропустить произвольное JSON-значение (для устойчивости парсера к лишним полям).
bool skip_json_value(std::string_view s, std::size_t& pos);

bool skip_json_object(std::string_view s, std::size_t& pos) {
    if (pos >= s.size() || s[pos] != '{') return false;
    ++pos;
    skip_ws(s, pos);
    if (pos < s.size() && s[pos] == '}') {
        ++pos;
        return true;
    }
    while (pos < s.size()) {
        skip_ws(s, pos);
        std::string key;
        if (!parse_json_string(s, pos, key)) return false;
        skip_ws(s, pos);
        if (pos >= s.size() || s[pos] != ':') return false;
        ++pos;
        skip_ws(s, pos);
        if (!skip_json_value(s, pos)) return false;
        skip_ws(s, pos);
        if (pos < s.size() && s[pos] == ',') {
            ++pos;
            continue;
        }
        if (pos < s.size() && s[pos] == '}') {
            ++pos;
            return true;
        }
        return false;
    }
    return false;
}

bool skip_json_array(std::string_view s, std::size_t& pos) {
    if (pos >= s.size() || s[pos] != '[') return false;
    ++pos;
    skip_ws(s, pos);
    if (pos < s.size() && s[pos] == ']') {
        ++pos;
        return true;
    }
    while (pos < s.size()) {
        skip_ws(s, pos);
        if (!skip_json_value(s, pos)) return false;
        skip_ws(s, pos);
        if (pos < s.size() && s[pos] == ',') {
            ++pos;
            continue;
        }
        if (pos < s.size() && s[pos] == ']') {
            ++pos;
            return true;
        }
        return false;
    }
    return false;
}

bool skip_json_value(std::string_view s, std::size_t& pos) {
    skip_ws(s, pos);
    if (pos >= s.size()) return false;
    char c = s[pos];
    if (c == '"') {
        std::string tmp;
        return parse_json_string(s, pos, tmp);
    }
    if (c == '{') return skip_json_object(s, pos);
    if (c == '[') return skip_json_array(s, pos);
    // Число, true, false, null
    std::size_t start = pos;
    while (pos < s.size() && s[pos] != ',' && s[pos] != '}' && s[pos] != ']' &&
           s[pos] != ' ' && s[pos] != '\t' && s[pos] != '\n' && s[pos] != '\r') {
        ++pos;
    }
    return pos > start;
}

/// Разобрать элемент массива artifacts: {"platform": "...", "url": "...", "archive_format": "..."}.
bool parse_artifact_object(std::string_view s, std::size_t& pos, BinArtifact& out) {
    skip_ws(s, pos);
    if (pos >= s.size() || s[pos] != '{') return false;
    ++pos;
    skip_ws(s, pos);
    if (pos < s.size() && s[pos] == '}') {
        ++pos;
        return true;
    }
    while (pos < s.size()) {
        skip_ws(s, pos);
        std::string key;
        if (!parse_json_string(s, pos, key)) return false;
        skip_ws(s, pos);
        if (pos >= s.size() || s[pos] != ':') return false;
        ++pos;
        skip_ws(s, pos);
        if (key == "platform") {
            if (!parse_json_string(s, pos, out.platform)) return false;
        } else if (key == "url") {
            if (!parse_json_string(s, pos, out.url)) return false;
        } else if (key == "archive_format") {
            if (!parse_json_string(s, pos, out.archive_format)) return false;
        } else {
            if (!skip_json_value(s, pos)) return false;
        }
        skip_ws(s, pos);
        if (pos < s.size() && s[pos] == ',') {
            ++pos;
            continue;
        }
        if (pos < s.size() && s[pos] == '}') {
            ++pos;
            return true;
        }
        return false;
    }
    return false;
}

/// Разобрать массив artifacts.
bool parse_artifacts_array(std::string_view s, std::size_t& pos, std::vector<BinArtifact>& out) {
    skip_ws(s, pos);
    if (pos >= s.size() || s[pos] != '[') return false;
    ++pos;
    skip_ws(s, pos);
    if (pos < s.size() && s[pos] == ']') {
        ++pos;
        return true;
    }
    while (pos < s.size()) {
        skip_ws(s, pos);
        BinArtifact art;
        if (!parse_artifact_object(s, pos, art)) return false;
        out.push_back(std::move(art));
        skip_ws(s, pos);
        if (pos < s.size() && s[pos] == ',') {
            ++pos;
            continue;
        }
        if (pos < s.size() && s[pos] == ']') {
            ++pos;
            return true;
        }
        return false;
    }
    return false;
}

/// Разобрать одну JSON-строку BinVersionInfo.
bool parse_version_info_json(std::string_view line, BinVersionInfo& out, std::string& err) {
    std::size_t pos = 0;
    skip_ws(line, pos);
    if (pos >= line.size() || line[pos] != '{') {
        err = "expected '{' at start of JSON object";
        return false;
    }
    ++pos;

    std::optional<std::string> raw_version;
    std::optional<std::string> raw_date;
    bool has_artifacts = false;

    skip_ws(line, pos);
    if (pos < line.size() && line[pos] == '}') {
        err = "missing required field `version`";
        return false;
    }

    while (pos < line.size()) {
        skip_ws(line, pos);
        std::string key;
        if (!parse_json_string(line, pos, key)) {
            err = "invalid JSON object key";
            return false;
        }
        skip_ws(line, pos);
        if (pos >= line.size() || line[pos] != ':') {
            err = "expected ':' after key `" + key + "`";
            return false;
        }
        ++pos;
        skip_ws(line, pos);

        if (key == "version") {
            std::string v;
            if (!parse_json_string(line, pos, v)) {
                err = "invalid string value for `version`";
                return false;
            }
            raw_version = std::move(v);
        } else if (key == "date") {
            std::string d;
            if (!parse_json_string(line, pos, d)) {
                err = "invalid string value for `date`";
                return false;
            }
            raw_date = std::move(d);
        } else if (key == "artifacts") {
            if (!parse_artifacts_array(line, pos, out.artifacts)) {
                err = "invalid array value for `artifacts`";
                return false;
            }
            has_artifacts = true;
        } else {
            if (!skip_json_value(line, pos)) {
                err = "invalid JSON value for field `" + key + "`";
                return false;
            }
        }

        skip_ws(line, pos);
        if (pos < line.size() && line[pos] == ',') {
            ++pos;
            continue;
        }
        if (pos < line.size() && line[pos] == '}') {
            ++pos;
            break;
        }
        err = "unexpected character in JSON object";
        return false;
    }

    if (!raw_version.has_value()) {
        err = "missing field `version`";
        return false;
    }
    try {
        out.version = yv::Version::parse(*raw_version);
    } catch (const std::exception& e) {
        err = std::string("invalid version `") + *raw_version + "`: " + e.what();
        return false;
    }
    out.date = raw_date.value_or("");
    if (!has_artifacts) {
        out.artifacts.clear();
    }
    return true;
}

/// Попытаться создать file:// URL из локального пути.
std::optional<yv::DisplaySafeUrl> path_to_file_url(const fs::path& p) {
    std::error_code ec;
    fs::path abs_p = fs::absolute(p, ec);
    return yv::DisplaySafeUrl::from_file_path(abs_p);
}

} // namespace

// ============================================================
// Binary
// ============================================================

std::string_view binary_name(Binary binary) noexcept {
    switch (binary) {
        case Binary::Ruff: return "ruff";
        case Binary::Ty: return "ty";
        case Binary::Uv: return "uv";
    }
    return "uv";
}

std::string binary_executable(Binary binary, std::string_view exe_suffix_arg) {
    std::string suffix(exe_suffix_arg);
    if (suffix.empty()) {
        // По умолчанию определяем расширение по хостовой ОС (на Unix -- пусто)
        auto host = yv::platform::Platform::from_env();
        if (std::holds_alternative<yv::platform::Platform>(host) &&
            std::get<yv::platform::Platform>(host).os.is_windows()) {
            suffix = ".exe";
        }
    }
    return std::string(binary_name(binary)) + suffix;
}

std::string_view binary_github_url_prefix(Binary binary) noexcept {
    switch (binary) {
        case Binary::Ruff: return RUFF_GITHUB_URL_PREFIX;
        case Binary::Ty: return TY_GITHUB_URL_PREFIX;
        case Binary::Uv: return UV_GITHUB_URL_PREFIX;
    }
    return UV_GITHUB_URL_PREFIX;
}

yv::VersionSpecifiers default_constraints(Binary binary) {
    switch (binary) {
        case Binary::Ruff:
            return yv::VersionSpecifiers::parse(">=0.15,<0.16");
        case Binary::Ty:
            return yv::VersionSpecifiers::parse(">=0,<2");
        case Binary::Uv:
            return yv::VersionSpecifiers::empty();
    }
    return yv::VersionSpecifiers::empty();
}

std::string_view binary_mirror_suffix(Binary binary) noexcept {
    switch (binary) {
        case Binary::Ruff: return RUFF_MIRROR_SUFFIX;
        case Binary::Ty: return TY_MIRROR_SUFFIX;
        case Binary::Uv: return "";
    }
    return "";
}

// ============================================================
// ArchiveFormat
// ============================================================

std::string_view archive_format_extension(ArchiveFormat fmt) noexcept {
    switch (fmt) {
        case ArchiveFormat::Zip: return "zip";
        case ArchiveFormat::TarGz: return "tar.gz";
    }
    return "tar.gz";
}

yv::filename::SourceDistExtension to_source_dist_extension(ArchiveFormat fmt) noexcept {
    switch (fmt) {
        case ArchiveFormat::Zip:
            return yv::filename::SourceDistExtension::Zip;
        case ArchiveFormat::TarGz:
            return yv::filename::SourceDistExtension::TarGz;
    }
    return yv::filename::SourceDistExtension::TarGz;
}

std::optional<ArchiveFormat> archive_format_from_source_dist(
    yv::filename::SourceDistExtension ext) noexcept {
    if (ext == yv::filename::SourceDistExtension::Zip) {
        return ArchiveFormat::Zip;
    }
    if (ext == yv::filename::SourceDistExtension::TarGz) {
        return ArchiveFormat::TarGz;
    }
    return std::nullopt;
}

yv::extract::ArchiveFormat to_extract_archive_format(ArchiveFormat fmt) noexcept {
    switch (fmt) {
        case ArchiveFormat::Zip: return yv::extract::ArchiveFormat::Zip;
        case ArchiveFormat::TarGz: return yv::extract::ArchiveFormat::TarGz;
    }
    return yv::extract::ArchiveFormat::TarGz;
}

// ============================================================
// BinInstallError
// ============================================================

bool BinInstallError::should_try_next_url() const noexcept {
    switch (kind) {
        case ErrorKind::Download:
        case ErrorKind::ManifestFetch:
        case ErrorKind::ManifestParse:
        case ErrorKind::ManifestUtf8:
        case ErrorKind::Stream:
        case ErrorKind::RetriedError:
            return true;
        default:
            return false;
    }
}

// ============================================================
// BinVersion
// ============================================================

BinVersion BinVersion::parse(std::string_view s) {
    if (to_lower_ascii(trim_ascii(s)) == "latest") {
        return BinVersion::latest();
    }
    // Сначала пробуем точную версию
    try {
        return BinVersion::pinned(yv::Version::parse(s));
    } catch (const std::exception&) {
        // Затем разбираем как спецификаторы версий
    }
    auto specs = yv::VersionSpecifiers::parse(s);
    return BinVersion::constraint(std::move(specs));
}

std::string BinVersion::to_string() const {
    switch (kind_) {
        case Kind::Default: return "default";
        case Kind::Latest: return "latest";
        case Kind::Pinned: return version_.has_value() ? version_->to_string() : "default";
        case Kind::Constraint: return specifiers_.has_value() ? specifiers_->to_string() : "";
    }
    return "default";
}

// ============================================================
// Построение URL (GitHub + зеркало Astral)
// ============================================================

std::vector<yv::DisplaySafeUrl> mirror_urls_with_astral_mirror(
    Binary binary,
    const yv::DisplaySafeUrl& canonical_url,
    std::optional<std::string_view> astral_mirror_url) {
    // Для uv зеркало не используется (паритет с uv-bin-install L156)
    if (binary == Binary::Uv) {
        return {canonical_url};
    }

    const std::string prefix(binary_github_url_prefix(binary));
    const std::string raw(canonical_url.as_str());
    if (raw.rfind(prefix, 0) != 0) {
        return {canonical_url};
    }
    const std::string_view suffix = std::string_view(raw).substr(prefix.size());

    // Пустое значение зеркала трактуется как отсутствие кастомного зеркала (см. тесты upstream)
    const auto custom_mirror = yv::statics::custom_astral_mirror_url(astral_mirror_url);
    const std::string mirror_base = yv::statics::astral_mirror_base_url(custom_mirror);
    const std::string mirror_str =
        mirror_base + std::string(binary_mirror_suffix(binary)) + std::string(suffix);

    std::vector<yv::DisplaySafeUrl> urls;
    urls.push_back(yv::DisplaySafeUrl::parse(mirror_str));
    // При использовании зеркала по умолчанию добавляем фоллбэк на канонический GitHub
    if (!custom_mirror.has_value()) {
        urls.push_back(canonical_url);
    }
    return urls;
}

std::vector<yv::DisplaySafeUrl> mirror_urls(Binary binary,
                                            const yv::DisplaySafeUrl& canonical_url) {
    auto env_mirror = yv::statics::astral_mirror_url_from_env();
    std::optional<std::string_view> mirror_view;
    if (env_mirror.has_value()) {
        mirror_view = std::string_view(*env_mirror);
    }
    return mirror_urls_with_astral_mirror(binary, canonical_url, mirror_view);
}

std::vector<yv::DisplaySafeUrl> download_urls_with_astral_mirror(
    Binary binary,
    std::string version,
    std::string_view platform,
    ArchiveFormat format,
    std::optional<std::string_view> astral_mirror_url) {
    std::string canonical_str;
    canonical_str.reserve(128);
    canonical_str += std::string(binary_github_url_prefix(binary));
    canonical_str += version;
    canonical_str += "/";
    canonical_str += binary_name(binary);
    canonical_str += "-";
    canonical_str += platform;
    canonical_str += ".";
    canonical_str += archive_format_extension(format);

    yv::DisplaySafeUrl canonical = yv::DisplaySafeUrl::parse(canonical_str);
    return mirror_urls_with_astral_mirror(binary, canonical, astral_mirror_url);
}

std::vector<yv::DisplaySafeUrl> download_urls(Binary binary,
                                              std::string version,
                                              std::string_view platform,
                                              ArchiveFormat format) {
    auto env_mirror = yv::statics::astral_mirror_url_from_env();
    std::optional<std::string_view> mirror_view;
    if (env_mirror.has_value()) {
        mirror_view = std::string_view(*env_mirror);
    }
    return download_urls_with_astral_mirror(binary, std::move(version), platform, format, mirror_view);
}

std::vector<yv::DisplaySafeUrl> download_urls(Binary binary,
                                              const yv::Version& version,
                                              std::string_view platform,
                                              ArchiveFormat format) {
    return download_urls(binary, version.to_string(), platform, format);
}

std::vector<yv::DisplaySafeUrl> manifest_urls_with_astral_mirror(
    Binary binary,
    std::optional<std::string_view> astral_mirror_url) {
    const auto custom_mirror = yv::statics::custom_astral_mirror_url(astral_mirror_url);
    const std::string mirror_base = yv::statics::astral_mirror_base_url(custom_mirror);
    const std::string name(binary_name(binary));

    const std::string mirror_url = mirror_base + std::string(VERSIONS_MANIFEST_MIRROR_SUFFIX) +
                                   "/" + name + ".ndjson";
    std::vector<yv::DisplaySafeUrl> urls;
    urls.push_back(yv::DisplaySafeUrl::parse(mirror_url));

    if (!custom_mirror.has_value()) {
        const std::string canonical_url =
            std::string(VERSIONS_MANIFEST_URL) + "/" + name + ".ndjson";
        urls.push_back(yv::DisplaySafeUrl::parse(canonical_url));
    }
    return urls;
}

std::vector<yv::DisplaySafeUrl> manifest_urls(Binary binary) {
    auto env_mirror = yv::statics::astral_mirror_url_from_env();
    std::optional<std::string_view> mirror_view;
    if (env_mirror.has_value()) {
        mirror_view = std::string_view(*env_mirror);
    }
    return manifest_urls_with_astral_mirror(binary, mirror_view);
}

// ============================================================
// ResolvedVersion и разбор манифеста
// ============================================================

ResolvedVersion ResolvedVersion::from_version_for_platform(
    Binary binary,
    yv::Version version,
    std::string_view platform_name,
    ArchiveFormat format,
    std::optional<std::string_view> astral_mirror_url) {
    auto urls = download_urls_with_astral_mirror(
        binary, version.to_string(), platform_name, format, astral_mirror_url);
    ResolvedVersion rv;
    rv.version = std::move(version);
    rv.platform_name = std::string(platform_name);
    rv.artifact_urls = std::move(urls);
    rv.archive_format = format;
    return rv;
}

ResolvedVersion ResolvedVersion::from_version(Binary binary, yv::Version version) {
    auto plat_res = yv::platform::Platform::from_env();
    if (std::holds_alternative<yv::platform::Error>(plat_res)) {
        throw BinInstallError(ErrorKind::Platform, "Failed to detect platform");
    }
    const auto& platform = std::get<yv::platform::Platform>(plat_res);
    std::string platform_name = platform.as_cargo_dist_triple();
    ArchiveFormat fmt = default_format_for_platform(platform);
    auto env_mirror = yv::statics::astral_mirror_url_from_env();
    std::optional<std::string_view> mirror_view;
    if (env_mirror.has_value()) {
        mirror_view = std::string_view(*env_mirror);
    }
    return from_version_for_platform(binary, std::move(version), platform_name, fmt, mirror_view);
}

std::variant<BinVersionInfo, BinInstallError> parse_manifest_line(std::string_view line) {
    BinVersionInfo info;
    std::string err;
    if (!parse_version_info_json(line, info, err)) {
        return BinInstallError(ErrorKind::ManifestParse, "Failed to parse version manifest: " + err);
    }
    return info;
}

std::variant<std::optional<ResolvedVersion>, BinInstallError> check_version_match(
    Binary binary,
    const BinVersionInfo& version_info,
    const std::optional<yv::VersionSpecifiers>& constraints,
    const std::optional<std::string>& exclude_newer,
    std::string_view platform_name,
    std::optional<std::string_view> astral_mirror_url) {
    // Пропуск версий новее отсечения exclude_newer
    if (exclude_newer.has_value() && !exclude_newer->empty() && !version_info.date.empty()) {
        auto cutoff = normalize_iso8601(*exclude_newer);
        auto date_norm = normalize_iso8601(version_info.date);
        if (cutoff.has_value() && date_norm.has_value()) {
            // Сравниваем строки без суффикса Z/дробной части до секунд
            if (date_norm->substr(0, 19) > cutoff->substr(0, 19)) {
                return std::optional<ResolvedVersion>{std::nullopt};
            }
        }
    }

    // Пропуск версий, не удовлетворяющих ограничениям
    if (constraints.has_value() && !constraints->is_empty()) {
        if (!constraints->contains(version_info.version)) {
            return std::optional<ResolvedVersion>{std::nullopt};
        }
    }

    // Поиск артефакта для платформы
    for (const BinArtifact& artifact : version_info.artifacts) {
        if (artifact.platform != platform_name) {
            continue;
        }
        yv::DisplaySafeUrl canonical_url = [&]() -> yv::DisplaySafeUrl {
            try {
                return yv::DisplaySafeUrl::parse(artifact.url);
            } catch (const std::exception& e) {
                throw BinInstallError(ErrorKind::UrlParse,
                                      "Failed to parse URL: " + artifact.url + ": " + e.what(),
                                      artifact.url);
            }
        }();

        ArchiveFormat fmt;
        if (artifact.archive_format == "tar.gz") {
            fmt = ArchiveFormat::TarGz;
        } else if (artifact.archive_format == "zip") {
            fmt = ArchiveFormat::Zip;
        } else {
            continue;
        }

        auto artifact_urls =
            mirror_urls_with_astral_mirror(binary, canonical_url, astral_mirror_url);
        ResolvedVersion rv;
        rv.version = version_info.version;
        rv.platform_name = artifact.platform;
        rv.artifact_urls = std::move(artifact_urls);
        rv.archive_format = fmt;
        return std::optional<ResolvedVersion>{std::move(rv)};
    }

    return std::optional<ResolvedVersion>{std::nullopt};
}

std::variant<ResolvedVersion, BinInstallError> resolve_version_from_manifest_content(
    Binary binary,
    std::string_view manifest_content,
    const std::optional<yv::VersionSpecifiers>& constraints,
    const std::optional<std::string>& exclude_newer,
    std::string_view platform_name,
    std::optional<std::string_view> astral_mirror_url) {
    std::size_t pos = 0;
    while (pos <= manifest_content.size()) {
        std::size_t nl = manifest_content.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos)
                                    ? manifest_content.substr(pos)
                                    : manifest_content.substr(pos, nl - pos);
        std::string trimmed = trim_ascii(line);
        if (!trimmed.empty()) {
            auto parsed = parse_manifest_line(trimmed);
            if (std::holds_alternative<BinInstallError>(parsed)) {
                // Ошибка разбора строки — возвращается наружу, чтобы вызывающий мог переключиться на запасной URL
                return std::get<BinInstallError>(parsed);
            }
            const BinVersionInfo& info = std::get<BinVersionInfo>(parsed);
            auto matched = check_version_match(
                binary, info, constraints, exclude_newer, platform_name, astral_mirror_url);
            if (std::holds_alternative<BinInstallError>(matched)) {
                return std::get<BinInstallError>(matched);
            }
            if (std::get<std::optional<ResolvedVersion>>(matched).has_value()) {
                return std::move(*std::get<std::optional<ResolvedVersion>>(matched));
            }
        }
        if (nl == std::string_view::npos) {
            break;
        }
        pos = nl + 1;
    }

    // Ничего не найдено
    if (constraints.has_value() && !constraints->is_empty()) {
        return BinInstallError(
            ErrorKind::NoMatchingVersion,
            "No version of " + std::string(binary_name(binary)) + " found matching `" +
                constraints->to_string() + "` for platform `" + std::string(platform_name) + "`");
    }
    return BinInstallError(
        ErrorKind::NoVersionForPlatform,
        "No version of " + std::string(binary_name(binary)) + " found for platform `" +
            std::string(platform_name) + "`");
}

// ============================================================
// Сетевые операции через libcurl
// ============================================================

uint64_t download_url_to_file(std::string_view url,
                              const fs::path& destination,
                              long timeout_secs) {
    std::error_code ec;
    if (destination.has_parent_path()) {
        fs::create_directories(destination.parent_path(), ec);
    }
    FILE* fp = std::fopen(destination.c_str(), "wb");
    if (!fp) {
        throw BinInstallError(ErrorKind::Io,
                              "Failed to open `" + destination.string() + "` for writing",
                              std::string(url));
    }
    CurlWriteContext ctx;
    ctx.dest_file = destination;
    ctx.fp = fp;

    long http_code = 0;
    std::string curl_err;
    CURLcode res = perform_curl_get(url, ctx, timeout_secs, true, &http_code, &curl_err);
    std::fclose(fp);

    if (res != CURLE_OK) {
        std::error_code rm_ec;
        fs::remove(destination, rm_ec);
        std::string msg = "Failed to download from: " + std::string(url);
        if (http_code > 0) {
            msg += " (HTTP " + std::to_string(http_code) + ")";
        }
        if (!curl_err.empty()) {
            msg += ": " + curl_err;
        }
        throw BinInstallError(ErrorKind::Download, msg, std::string(url), {}, curl_err);
    }
    if (http_code != 0 && (http_code < 200 || http_code >= 300)) {
        std::error_code rm_ec;
        fs::remove(destination, rm_ec);
        throw BinInstallError(ErrorKind::Download,
                              "Failed to download from: " + std::string(url) +
                                  " (HTTP " + std::to_string(http_code) + ")",
                              std::string(url));
    }
    return ctx.bytes_written;
}

std::string download_url_to_string(std::string_view url, long timeout_secs) {
    std::string buffer;
    buffer.reserve(8192);
    CurlWriteContext ctx;
    ctx.mem_buf = &buffer;

    long http_code = 0;
    std::string curl_err;
    CURLcode res = perform_curl_get(url, ctx, timeout_secs, true, &http_code, &curl_err);
    if (res != CURLE_OK || (http_code != 0 && (http_code < 200 || http_code >= 300))) {
        std::string msg = "Failed to fetch version manifest from: " + std::string(url);
        if (http_code > 0) {
            msg += " (HTTP " + std::to_string(http_code) + ")";
        }
        if (!curl_err.empty()) {
            msg += ": " + curl_err;
        }
        throw BinInstallError(ErrorKind::ManifestFetch, msg, std::string(url), {}, curl_err);
    }
    return buffer;
}

bool verify_sha256(const fs::path& file_path,
                   std::string_view expected_sha256,
                   std::string* actual_hex_out) {
    std::string normalized = normalize_sha256_hex(expected_sha256);
    std::string actual = yv::extract::sha256_file_hex(file_path);
    if (actual_hex_out) {
        *actual_hex_out = actual;
    }
    return !normalized.empty() && normalized == to_lower_ascii(actual);
}

// ============================================================
// Кэш и установка бинарников
// ============================================================

yv::cache::CacheEntry binary_cache_entry(const yv::cache::Cache& cache,
                                         Binary binary,
                                         std::string_view version,
                                         std::string_view platform_name,
                                         std::string_view exe_suffix_arg) {
    fs::path dir = cache.bucket(yv::cache::CacheBucket::Binaries) /
                   fs::path(std::string(binary_name(binary))) /
                   fs::path(std::string(version)) /
                   fs::path(std::string(platform_name));
    return yv::cache::CacheEntry(dir, fs::path(binary_executable(binary, exe_suffix_arg)));
}

fs::path bin_install_from_urls(Binary binary,
                               std::string_view version,
                               const std::vector<yv::DisplaySafeUrl>& download_urls,
                               ArchiveFormat format,
                               std::string_view platform_name,
                               yv::cache::Cache& cache,
                               Reporter* reporter,
                               std::optional<std::string_view> expected_sha256,
                               uint32_t max_retries,
                               long timeout_secs,
                               std::string_view exe_suffix_arg) {
    if (download_urls.empty()) {
        throw BinInstallError(ErrorKind::Download,
                              "No download URLs available for `" + std::string(binary_name(binary)) + "`");
    }

    const std::string version_str(version);
    const std::string platform_str(platform_name);
    const std::string exe_name = binary_executable(binary, exe_suffix_arg);

    auto cache_entry = binary_cache_entry(cache, binary, version_str, platform_str, exe_suffix_arg);
    const fs::path cache_dir = cache_entry.dir();
    const fs::path target_path = cache_entry.path();
    const fs::path lock_path = cache_entry.with_file(".lock").path();

    // Создаём каталог кэша перед блокировкой .lock
    std::error_code ec;
    fs::create_directories(cache_dir, ec);
    if (ec) {
        throw BinInstallError(ErrorKind::Io,
                              "Failed to create cache directory `" + cache_dir.string() + "`: " + ec.message());
    }

    // Блокируем установку, чтобы исключить гонки между процессами
    auto lock = yv::fs_util::LockedFile::acquire(lock_path,
                                                 yv::fs_util::LockedFileMode::Exclusive,
                                                 std::string(binary_name(binary)) + " " + version_str);

    // Если бинарник уже установлен — переиспользуем кэш
    if (fs::exists(target_path, ec) && !ec) {
        return target_path;
    }

    NoopReporter default_reporter;
    Reporter* active_reporter = reporter ? reporter : &default_reporter;

    BinInstallError last_error(ErrorKind::Download, "Failed to install binary");
    bool have_error = false;

    const std::string bin_dir_name = std::string(binary_name(binary)) + "-" + platform_str;

    for (const yv::DisplaySafeUrl& url : download_urls) {
        const std::string url_str(url.as_str());
        MaybeFileUrl file_url = parse_file_url(url_str);

        for (uint32_t attempt = 0; attempt <= max_retries; ++attempt) {
            try {
                // Временный каталог для загрузки и распаковки внутри корзины binaries
                yv::fs_util::TempDir temp_dir(cache.bucket(yv::cache::CacheBucket::Binaries) / "tmp-");

                fs::path archive_path;
                uint64_t archive_size = 0;

                if (file_url.is_file) {
                    if (!fs::is_regular_file(file_url.path)) {
                        throw BinInstallError(ErrorKind::Download,
                                              "Local archive not found: " + file_url.path.string(),
                                              url_str);
                    }
                    archive_path = file_url.path;
                    archive_size = fs::file_size(archive_path, ec);
                } else {
                    archive_path = temp_dir.path() / ("archive." + std::string(archive_format_extension(format)));
                    std::size_t dl_id = active_reporter->on_download_start(binary_name(binary), yv::Version::parse(version_str), std::nullopt);
                    archive_size = download_url_to_file(url_str, archive_path, timeout_secs);
                    active_reporter->on_download_progress(dl_id, archive_size);
                    active_reporter->on_download_complete(dl_id);
                }

                // Проверка контрольной суммы SHA-256 (при наличии)
                if (expected_sha256.has_value() && !expected_sha256->empty()) {
                    std::string actual_hex;
                    if (!verify_sha256(archive_path, *expected_sha256, &actual_hex)) {
                        throw BinInstallError(
                            ErrorKind::ChecksumMismatch,
                            "SHA-256 checksum mismatch for `" + std::string(binary_name(binary)) + "` " +
                                version_str + ": expected " + normalize_sha256_hex(*expected_sha256) +
                                ", got " + actual_hex,
                            url_str);
                    }
                }

                // Распаковка архива во временную директорию через yv-extract
                fs::path extract_dir = temp_dir.path() / "extracted";
                fs::create_directories(extract_dir, ec);

                yv::extract::ExtractOptions ext_opts;
                ext_opts.preserve_permissions = true;
                ext_opts.validate_paths = true;

                try {
                    yv::extract::extract_archive_with_options(
                        archive_path, extract_dir, to_extract_archive_format(format), ext_opts);
                } catch (const std::exception& ex) {
                    throw BinInstallError(ErrorKind::Extract,
                                          std::string("Failed to extract archive: ") + ex.what(),
                                          url_str);
                }

                // Поиск извлечённого бинарника (паритет с upstream download_and_unpack L826-844)
                fs::path extracted_binary;
                if (format == ArchiveFormat::Zip) {
                    // Windows ZIP-архивы содержат бинарник прямо в корне (с фолбэком без .exe)
                    extracted_binary = extract_dir / exe_name;
                    if (!fs::exists(extracted_binary, ec)) {
                        fs::path fallback = extract_dir / std::string(binary_name(binary));
                        if (fs::exists(fallback, ec)) {
                            extracted_binary = std::move(fallback);
                        }
                    }
                } else {
                    // tar.gz содержит бинарник в подкаталоге <name>-<platform>/
                    extracted_binary = extract_dir / bin_dir_name / exe_name;
                    if (!fs::exists(extracted_binary, ec)) {
                        fs::path fallback = extract_dir / bin_dir_name / std::string(binary_name(binary));
                        if (fs::exists(fallback, ec)) {
                            extracted_binary = std::move(fallback);
                        }
                    }
                }

                if (!fs::exists(extracted_binary, ec) || ec) {
                    throw BinInstallError(
                        ErrorKind::BinaryNotFound,
                        "Binary not found in archive at expected location: " + extracted_binary.string(),
                        url_str,
                        extracted_binary);
                }

                // Переносим бинарник в итоговое место кэша
                fs::create_directories(target_path.parent_path(), ec);
                yv::fs_util::rename_with_retry(extracted_binary, target_path);

                // Выставляем бит исполняемости (+x) на Unix
                yv::fs_util::make_executable(target_path);

                return target_path;
            } catch (BinInstallError& err) {
                last_error = std::move(err);
                have_error = true;
                if (!last_error.should_try_next_url()) {
                    // Ошибки вроде несовпадения хеша или отсутствия бинарника в архиве
                    // не повторяем бесконечно, но пробуем следующий URL если он есть
                    break;
                }
                if (attempt < max_retries) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100U * (1U << attempt)));
                }
            } catch (const std::exception& ex) {
                last_error = BinInstallError(ErrorKind::Io,
                                             std::string("Failed to install binary: ") + ex.what(),
                                             url_str);
                have_error = true;
                break;
            }
        }
        // Если ошибка не допускает фоллбэк на следующий URL (кроме ChecksumMismatch при нескольких зеркалах),
        // прекращаем перебор URL.
        if (have_error && !last_error.should_try_next_url() &&
            last_error.kind != ErrorKind::ChecksumMismatch &&
            last_error.kind != ErrorKind::BinaryNotFound) {
            throw last_error;
        }
    }

    if (have_error) {
        throw last_error;
    }
    throw BinInstallError(ErrorKind::Download,
                          "Failed to install `" + std::string(binary_name(binary)) + "`");
}

fs::path bin_install(Binary binary,
                     const ResolvedVersion& resolved,
                     yv::cache::Cache& cache,
                     Reporter* reporter,
                     std::optional<std::string_view> expected_sha256) {
    return bin_install_from_urls(binary,
                                 resolved.version.to_string(),
                                 resolved.artifact_urls,
                                 resolved.archive_format,
                                 resolved.platform_name,
                                 cache,
                                 reporter,
                                 expected_sha256);
}

ResolvedVersion find_matching_version(Binary binary,
                                      const std::optional<yv::VersionSpecifiers>& constraints,
                                      const std::optional<std::string>& exclude_newer,
                                      std::optional<std::string_view> astral_mirror_url,
                                      long timeout_secs) {
    auto plat_res = yv::platform::Platform::from_env();
    if (std::holds_alternative<yv::platform::Error>(plat_res)) {
        throw BinInstallError(ErrorKind::Platform, "Failed to detect platform");
    }
    const std::string platform_name =
        std::get<yv::platform::Platform>(plat_res).as_cargo_dist_triple();

    auto urls = manifest_urls_with_astral_mirror(binary, astral_mirror_url);
    BinInstallError last_error(ErrorKind::ManifestFetch, "Failed to fetch version manifest");

    for (const yv::DisplaySafeUrl& url : urls) {
        try {
            std::string content = download_url_to_string(url.as_str(), timeout_secs);
            auto result = resolve_version_from_manifest_content(
                binary, content, constraints, exclude_newer, platform_name, astral_mirror_url);
            if (std::holds_alternative<ResolvedVersion>(result)) {
                return std::move(std::get<ResolvedVersion>(result));
            }
            BinInstallError err = std::move(std::get<BinInstallError>(result));
            // Если версия не найдена (NoMatchingVersion / NoVersionForPlatform) —
            // НЕ откатываемся на следующий URL (паритет с test_manifest_no_matching_version_does_not_fallback).
            if (!err.should_try_next_url()) {
                throw err;
            }
            last_error = std::move(err);
        } catch (BinInstallError& err) {
            last_error = std::move(err);
            if (!last_error.should_try_next_url()) {
                throw last_error;
            }
        }
    }

    throw last_error;
}

std::optional<fs::path> find_installed_binary(const yv::cache::Cache& cache,
                                              Binary binary,
                                              std::optional<std::string_view> version,
                                              std::optional<std::string_view> platform_name) {
    const fs::path base = cache.bucket(yv::cache::CacheBucket::Binaries) /
                          fs::path(std::string(binary_name(binary)));
    std::error_code ec;
    if (!fs::is_directory(base, ec)) {
        return std::nullopt;
    }
    // Подбор триплета платформы, если он явно не задан
    std::string plat_str;
    if (platform_name.has_value()) {
        plat_str = std::string(*platform_name);
    } else {
        auto plat_res = yv::platform::Platform::from_env();
        if (std::holds_alternative<yv::platform::Platform>(plat_res)) {
            plat_str = std::get<yv::platform::Platform>(plat_res).as_cargo_dist_triple();
        }
    }
    const std::string_view exe_suffix =
        (plat_str.find("windows") != std::string::npos) ? ".exe" : "";
    const std::string exe_name = binary_executable(binary, exe_suffix);

    if (version.has_value()) {
        fs::path candidate = base / fs::path(std::string(*version)) /
                             fs::path(plat_str) / fs::path(exe_name);
        if (fs::is_regular_file(candidate, ec) && !ec) {
            return candidate;
        }
        return std::nullopt;
    }

    // Поиск любой установленной версии (выбираем максимальную по версии)
    std::optional<yv::Version> best_version;
    fs::path best_path;
    for (const auto& ver_entry : fs::directory_iterator(base, ec)) {
        if (ec || !ver_entry.is_directory(ec)) continue;
        std::string ver_str = ver_entry.path().filename().string();
        yv::Version parsed;
        try {
            parsed = yv::Version::parse(ver_str);
        } catch (...) {
            continue;
        }

        std::vector<fs::path> plat_dirs;
        if (!plat_str.empty()) {
            plat_dirs.push_back(ver_entry.path() / fs::path(plat_str));
        }
        for (const auto& sub : fs::directory_iterator(ver_entry.path(), ec)) {
            if (ec || !sub.is_directory(ec)) continue;
            plat_dirs.push_back(sub.path());
        }

        for (const fs::path& pdir : plat_dirs) {
            fs::path candidate = pdir / fs::path(exe_name);
            if (fs::is_regular_file(candidate, ec) && !ec) {
                if (!best_version.has_value() || parsed > *best_version) {
                    best_version = parsed;
                    best_path = candidate;
                }
            }
        }
    }

    if (best_version.has_value()) {
        return best_path;
    }
    return std::nullopt;
}

fs::path bin_install(const BinInstallOptions& options, yv::cache::Cache& cache) {
    // Определение платформы и триплета
    yv::platform::Platform plat;
    if (options.platform.has_value()) {
        plat = *options.platform;
    } else {
        auto plat_res = yv::platform::Platform::from_env();
        if (std::holds_alternative<yv::platform::Error>(plat_res)) {
            throw BinInstallError(ErrorKind::Platform, "Failed to detect platform");
        }
        plat = std::get<yv::platform::Platform>(plat_res);
    }

    const std::string platform_name =
        options.platform_name.value_or(plat.as_cargo_dist_triple());
    const ArchiveFormat format = default_format_for_platform(plat);

    std::optional<std::string_view> mirror_view;
    if (options.astral_mirror_url.has_value()) {
        mirror_view = std::string_view(*options.astral_mirror_url);
    } else {
        auto env_mirror = yv::statics::astral_mirror_url_from_env();
        if (env_mirror.has_value()) {
            mirror_view = std::string_view(*env_mirror);
        }
    }

    // Если передан локальный архив (offline-режим / тесты)
    if (options.local_archive_path.has_value()) {
        auto file_url = path_to_file_url(*options.local_archive_path);
        if (!file_url.has_value()) {
            throw BinInstallError(ErrorKind::UrlParse,
                                  "Failed to build file URL for `" +
                                      options.local_archive_path->string() + "`");
        }
        std::string ver_str = "0.0.0";
        if (options.resolved.has_value()) {
            ver_str = options.resolved->version.to_string();
        } else if (options.version.is_pinned() && options.version.pinned_version().has_value()) {
            ver_str = options.version.pinned_version()->to_string();
        }
        const std::string_view target_exe_suffix = plat.os.is_windows() ? ".exe" : "";
        return bin_install_from_urls(options.binary,
                                     ver_str,
                                     {*file_url},
                                     format,
                                     platform_name,
                                     cache,
                                     nullptr,
                                     options.expected_sha256.has_value()
                                         ? std::optional<std::string_view>(*options.expected_sha256)
                                         : std::nullopt,
                                     options.max_retries,
                                     options.timeout_secs,
                                     target_exe_suffix);
    }

    // Если подготовлена ResolvedVersion
    if (options.resolved.has_value()) {
        return bin_install(options.binary,
                           *options.resolved,
                           cache,
                           nullptr,
                           options.expected_sha256.has_value()
                               ? std::optional<std::string_view>(*options.expected_sha256)
                               : std::nullopt);
    }

    // Разрешение версии
    ResolvedVersion resolved;
    switch (options.version.kind()) {
        case BinVersion::Kind::Pinned:
            resolved = ResolvedVersion::from_version_for_platform(
                options.binary,
                *options.version.pinned_version(),
                platform_name,
                format,
                mirror_view);
            break;
        case BinVersion::Kind::Latest: {
            // Для latest ограничений нет
            resolved = find_matching_version(options.binary, std::nullopt, options.exclude_newer,
                                             mirror_view, options.timeout_secs);
            break;
        }
        case BinVersion::Kind::Constraint:
            resolved = find_matching_version(options.binary, options.version.specifiers(),
                                             options.exclude_newer, mirror_view, options.timeout_secs);
            break;
        case BinVersion::Kind::Default:
        default: {
            auto constraints = default_constraints(options.binary);
            std::optional<yv::VersionSpecifiers> opt_constraints;
            if (!constraints.is_empty()) {
                opt_constraints = constraints;
            }
            resolved = find_matching_version(options.binary, opt_constraints, options.exclude_newer,
                                             mirror_view, options.timeout_secs);
            break;
        }
    }

    return bin_install(options.binary,
                       resolved,
                       cache,
                       nullptr,
                       options.expected_sha256.has_value()
                           ? std::optional<std::string_view>(*options.expected_sha256)
                           : std::nullopt);
}

fs::path find_or_install_binary(const BinInstallOptions& options, yv::cache::Cache& cache) {
    // Если задан локальный архив, кэш-хит не проверяем (всегда идёт через локальную установку)
    if (!options.local_archive_path.has_value()) {
        // Вычисляем эффективный триплет платформы для поиска в кэше
        std::string plat_name;
        if (options.platform_name.has_value()) {
            plat_name = *options.platform_name;
        } else if (options.platform.has_value()) {
            plat_name = options.platform->as_cargo_dist_triple();
        } else {
            auto plat_res = yv::platform::Platform::from_env();
            if (std::holds_alternative<yv::platform::Platform>(plat_res)) {
                plat_name = std::get<yv::platform::Platform>(plat_res).as_cargo_dist_triple();
            }
        }

        // Сначала проверяем кэш, если версия однозначно известна (Pinned или ResolvedVersion)
        if (options.resolved.has_value()) {
            const std::string resolved_plat = options.resolved->platform_name.empty()
                                                  ? plat_name
                                                  : options.resolved->platform_name;
            if (auto existing = find_installed_binary(
                    cache, options.binary, options.resolved->version.to_string(), resolved_plat)) {
                return *existing;
            }
        } else if (options.version.is_pinned() && options.version.pinned_version().has_value()) {
            if (auto existing = find_installed_binary(
                    cache, options.binary, options.version.pinned_version()->to_string(), plat_name)) {
                return *existing;
            }
        }
    }
    return bin_install(options, cache);
}

// ============================================================
// Совместимость со старыми функциями bin-install.hpp (без внешних оболочек)
// ============================================================

fs::path bin_dir(const std::string& venv_path) {
    return fs::path(venv_path) / "bin";
}

bool install_bin(const std::string& package, const std::string& venv_path) {
    std::error_code ec;
    auto bd = bin_dir(venv_path);
    fs::create_directories(bd, ec);
    if (ec) {
        return false;
    }

    // Если имя соответствует известной бинарной утилите, устанавливаем через yv-bin-install
    std::string lower = to_lower_ascii(package);
    std::optional<Binary> known;
    if (lower == "ruff") known = Binary::Ruff;
    else if (lower == "ty") known = Binary::Ty;
    else if (lower == "uv" || lower == "yv") known = Binary::Uv;

    if (known.has_value()) {
        try {
            auto cache = yv::cache::Cache::temp();
            BinInstallOptions opts;
            opts.binary = *known;
            opts.version = BinVersion::latest();
            fs::path installed = find_or_install_binary(opts, cache);
            fs::path dest = bd / installed.filename();
            yv::fs_util::copy_atomic_sync(installed, dest, &ec);
            if (!ec) {
                yv::fs_util::make_executable(dest);
                return true;
            }
        } catch (...) {
            return false;
        }
    }

    // Для произвольного локального файла/скрипта в каталоге bin проверяем его наличие и +x
    fs::path candidate = bd / fs::path(package);
    if (fs::exists(candidate, ec)) {
        yv::fs_util::make_executable(candidate);
        return true;
    }
    return false;
}

bool uninstall_bin(const std::string& package, const std::string& venv_path) {
    std::error_code ec;
    fs::path target = bin_dir(venv_path) / fs::path(package);
    if (fs::exists(target, ec)) {
        fs::remove(target, ec);
    }
    return !ec;
}

std::vector<std::string> list_bins(const std::string& venv_path) {
    std::vector<std::string> result;
    std::error_code ec;
    fs::path bd = bin_dir(venv_path);
    if (!fs::is_directory(bd, ec)) {
        return result;
    }
    for (const auto& entry : fs::directory_iterator(bd, ec)) {
        if (ec) break;
        std::error_code fec;
        if (entry.is_regular_file(fec) || entry.is_symlink(fec)) {
            result.push_back(entry.path().filename().string());
        }
    }
    return result;
}

} // namespace yv::bin_install
