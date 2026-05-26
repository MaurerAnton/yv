#include "yv/client.hpp"
#include <algorithm>
#include <cstring>
#include <curl/curl.h>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace yv::client {

// ============================================================
// CURL helper: write callback for capturing response body
// ============================================================
namespace {

size_t curl_write_callback(void* contents, size_t size, size_t nmemb, void* userp) {
    auto* str = static_cast<std::string*>(userp);
    size_t total = size * nmemb;
    str->append(static_cast<char*>(contents), total);
    return total;
}

size_t curl_discard_callback(void*, size_t size, size_t nmemb, void*) {
    return size * nmemb;
}

struct CurlGlobal {
    CurlGlobal() { curl_global_init(CURL_GLOBAL_DEFAULT); }
    ~CurlGlobal() { curl_global_cleanup(); }
};
static CurlGlobal curl_init;

// ============================================================
// Real HTTP request using libcurl
// ============================================================

std::optional<std::string> curl_get(const std::string& url,
                                     const std::string& user_agent = "yv/0.1.0",
                                     int timeout_secs = 30,
                                     const std::string* username = nullptr,
                                     const std::string* password = nullptr) {
    CURL* curl = curl_easy_init();
    if (!curl) return std::nullopt;

    std::string response;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeout_secs));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(timeout_secs));
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, ""); // enable all encodings
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);

    // Auth
    if (username && password) {
        std::string userpwd = *username + ":" + *password;
        curl_easy_setopt(curl, CURLOPT_USERPWD, userpwd.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPAUTH, CURLAUTH_BASIC);
    }

    CURLcode res = curl_easy_perform(curl);

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK || (http_code != 200 && http_code != 302 && http_code != 301)) {
        return std::nullopt;
    }

    return response;
}

// ============================================================
// File download using libcurl
// ============================================================

bool curl_download(const std::string& url, const std::string& dest_path,
                   std::function<void(uint64_t, uint64_t)> progress = {}) {
    CURL* curl = curl_easy_init();
    if (!curl) return false;

    std::filesystem::create_directories(
        std::filesystem::path(dest_path).parent_path());

    FILE* fp = fopen(dest_path.c_str(), "wb");
    if (!fp) { curl_easy_cleanup(curl); return false; }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, nullptr);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "yv/0.1.0");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 300L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);

    // Progress callback
    if (progress) {
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION,
            +[](void* clientp, curl_off_t dltotal, curl_off_t dlnow,
                curl_off_t, curl_off_t) -> int {
                auto* cb = static_cast<std::function<void(uint64_t, uint64_t)>*>(clientp);
                (*cb)(static_cast<uint64_t>(dlnow), static_cast<uint64_t>(dltotal));
                return 0;
            });
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &progress);
    }

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);
    fclose(fp);

    if (res != CURLE_OK || (http_code != 200 && http_code != 302)) {
        std::filesystem::remove(dest_path);
        return false;
    }

    return true;
}

// ============================================================
// URL reachability check using libcurl
// ============================================================

bool curl_is_reachable(const std::string& url, int timeout_secs) {
    CURL* curl = curl_easy_init();
    if (!curl) return false;

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_discard_callback);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeout_secs));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(timeout_secs));
    curl_easy_setopt(curl, CURLOPT_NOBODY, 1L); // HEAD request
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "yv/0.1.0");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L); // Be lenient for connectivity check

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) return false;
    return http_code >= 200 && http_code < 400;
}

} // anonymous namespace

// ============================================================
// RegistryClient
// ============================================================

std::optional<std::string> RegistryClient::fetch_simple_index(
    const std::string& package_name, const std::string& index_url) {
    std::string url = index_url;
    if (!url.ends_with("/")) url += "/";
    // PEP 503: normalize package name
    std::string normalized = package_name;
    for (auto& c : normalized) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (c == '.' || c == '_') c = '-';
    }
    url += normalized + "/";
    return make_request(url);
}

std::optional<std::string> RegistryClient::fetch_package_metadata(
    const std::string& package_name, const std::string& version,
    const std::string& index_url) {
    std::string url = "https://pypi.org/pypi/" + package_name + "/" + version + "/json";
    return make_request(url);
}

std::optional<std::string> RegistryClient::download_file(
    const std::string& url, const std::string& dest_path,
    std::function<void(uint64_t, uint64_t)> progress) {
    if (curl_download(url, dest_path, progress)) {
        return dest_path;
    }
    return std::nullopt;
}

bool RegistryClient::is_reachable(const std::string& url,
                                   std::chrono::seconds timeout) {
    return curl_is_reachable(url, static_cast<int>(timeout.count()));
}

void RegistryClient::set_auth(const std::string& registry_url,
                                const std::string& username,
                                const std::string& password) {
    auth_[registry_url] = {username, password};
}

std::optional<std::string> RegistryClient::make_request(
    const std::string& url, const std::string& method) {
    // Check cache first
    auto it = response_cache_.find(url);
    if (it != response_cache_.end()) return it->second;

    // Resolve auth
    const std::string* user = nullptr;
    const std::string* pass = nullptr;
    for (auto& [reg, creds] : auth_) {
        if (url.starts_with(reg)) {
            user = &creds.first;
            pass = &creds.second;
            break;
        }
    }

    auto response = curl_get(url, "yv/0.1.0", 30, user, pass);
    if (response) {
        response_cache_[url] = *response;
    }
    return response;
}

// ============================================================
// CachedClient — UNCHANGED (already real C++)
// ============================================================

void CachedClient::set_cache_dir(const std::string& dir) {
    cache_dir_ = dir;
    client_.set_cache_dir(dir);
}

bool CachedClient::is_fresh(const std::string& cache_key,
                              std::chrono::seconds max_age) {
    auto it = memory_cache_.find(cache_key);
    if (it == memory_cache_.end()) return false;
    auto age = std::chrono::system_clock::now() - it->second.first;
    return age < max_age;
}

std::optional<std::string> CachedClient::get_cached(
    const std::string& cache_key) {
    auto it = memory_cache_.find(cache_key);
    if (it != memory_cache_.end()) return it->second.second;
    return std::nullopt;
}

void CachedClient::set_cached(const std::string& cache_key,
                                const std::string& response) {
    memory_cache_[cache_key] = {std::chrono::system_clock::now(), response};
}

std::optional<std::string> CachedClient::fetch_cached(
    std::function<std::optional<std::string>()> fetcher,
    const std::string& cache_key) {
    if (is_fresh(cache_key)) return get_cached(cache_key);
    auto result = fetcher();
    if (result) set_cached(cache_key, *result);
    return result;
}

void CachedClient::clear() { memory_cache_.clear(); }

// ============================================================
// PyPIClient — UNCHANGED logic, uses real HTTP underneath
// ============================================================

std::vector<std::string> PypiClient::fetch_package_versions(
    const std::string& package_name) {
    auto html = cached_client_.client().fetch_simple_index(
        package_name, index_url_);
    if (!html) return {};

    auto index = FlatIndex::parse(*html);
    auto urls = index.find_package_urls(package_name);

    std::vector<std::string> versions;
    std::regex re(R"(/(\d+\.\d+(?:\.\d+)?(?:[a-z]+\d+)?)/)");
    for (auto& url : urls) {
        std::smatch match;
        if (std::regex_search(url, match, re)) {
            versions.push_back(match[1].str());
        }
    }
    return versions;
}

std::vector<dist::File> PypiClient::fetch_version_files(
    const std::string& package_name, const std::string& version) {
    auto json = cached_client_.client().fetch_package_metadata(
        package_name, version, index_url_);
    if (!json) return {};

    std::vector<dist::File> files;
    auto& data = *json;
    size_t pos = 0;
    while ((pos = data.find("\"filename\":", pos)) != std::string::npos) {
        auto start = data.find('"', pos + 12);
        auto end = data.find('"', start + 1);
        if (start != std::string::npos && end != std::string::npos) {
            std::string fn = data.substr(start + 1, end - start - 1);
            files.push_back(dist::File(fn, 0, ""));
            pos = end + 1;
        } else {
            break;
        }
    }
    return files;
}

std::optional<dist::File> PypiClient::find_best_wheel(
    const std::string& package_name, const std::string& version) {
    auto files = fetch_version_files(package_name, version);
    for (auto& f : files) {
        auto fn = f.filename();
#ifdef __linux__
        if (fn.find("manylinux") != std::string::npos ||
            fn.find("linux") != std::string::npos ||
            fn.find("-any") != std::string::npos) return f;
#elif defined(__APPLE__)
        if (fn.find("macosx") != std::string::npos ||
            fn.find("-any") != std::string::npos) return f;
#elif defined(_WIN32)
        if (fn.find("win") != std::string::npos ||
            fn.find("-any") != std::string::npos) return f;
#endif
    }
    if (!files.empty()) return files[0];
    return std::nullopt;
}

std::optional<std::string> PypiClient::download_dist(
    const dist::File& file, const std::string& dest_dir) {
    std::string url = "https://files.pythonhosted.org/packages/";
    url += file.filename();
    auto dest = dest_dir + "/" + file.filename();
    if (cached_client_.client().download_file(url, dest)) {
        return dest;
    }
    return std::nullopt;
}

// ============================================================
// FlatIndex — UNCHANGED (already real C++)
// ============================================================

FlatIndex FlatIndex::parse(std::string_view html) {
    FlatIndex index;
    std::string content(html);
    std::regex link_re(R"(<a\s+[^>]*href=\"([^\"]+)\"[^>]*>(.*?)</a>)");
    std::string::const_iterator start = content.cbegin();
    std::smatch m;
    while (std::regex_search(start, content.cend(), m, link_re)) {
        index.packages_.emplace_back(m[1].str(), m[2].str());
        start = m.suffix().first;
    }
    return index;
}

std::vector<std::string> FlatIndex::find_package_urls(
    const std::string& package_name) const {
    std::vector<std::string> urls;
    std::string normalized = package_name;
    for (auto& c : normalized)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (auto& [name, url] : packages_) {
        std::string n = name;
        for (auto& c : n)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (n == normalized) urls.push_back(url);
    }
    return urls;
}

// ============================================================
// Connectivity — uses real libcurl
// ============================================================

bool Connectivity::check_pypi(std::chrono::seconds timeout) {
    return check_url("https://pypi.org/simple/", timeout);
}

bool Connectivity::check_url(const std::string& url,
                              std::chrono::seconds timeout) {
    return curl_is_reachable(url, static_cast<int>(timeout.count()));
}

bool Connectivity::is_offline() {
    const char* offline = std::getenv("YV_OFFLINE");
    if (offline && offline[0] == '1') return true;
    return !check_pypi(std::chrono::seconds(3));
}

} // namespace yv::client
