#pragma once
// yv-client: HTTP client for interacting with PyPI and other registries
// C++20 translation of uv-client from uv

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "yv/distribution_types.hpp"
#include "yv/pep440.hpp"

namespace yv::client {

// ============================================================
// Registry client — communicates with PyPI/registry APIs
// ============================================================
class RegistryClient {
public:
    RegistryClient() = default;

    /// Set the cache directory for HTTP responses
    void set_cache_dir(const std::string& dir) { cache_dir_ = dir; }

    /// Fetch the simple index page for a package (list of available versions/files)
    std::optional<std::string> fetch_simple_index(const std::string& package_name,
                                                    const std::string& index_url);

    /// Fetch metadata for a specific package version (JSON API)
    std::optional<std::string> fetch_package_metadata(const std::string& package_name,
                                                        const std::string& version,
                                                        const std::string& index_url);

    /// Download a file from a URL
    std::optional<std::string> download_file(const std::string& url,
                                              const std::string& dest_path,
                                              std::function<void(uint64_t, uint64_t)> progress = {});

    /// Check if a URL is reachable
    bool is_reachable(const std::string& url, std::chrono::seconds timeout = std::chrono::seconds(30));

    /// Set authentication for a registry
    void set_auth(const std::string& registry_url,
                  const std::string& username,
                  const std::string& password);

private:
    std::string cache_dir_;
    std::unordered_map<std::string, std::pair<std::string, std::string>> auth_;
    std::unordered_map<std::string, std::string> response_cache_;

    std::optional<std::string> make_request(const std::string& url,
                                              const std::string& method = "GET");
    bool download_with_curl(const std::string& url, const std::string& dest_path);
};

// ============================================================
// Cached client — wraps RegistryClient with persistent caching
// ============================================================
class CachedClient {
public:
    CachedClient() = default;

    /// Set the cache directory
    void set_cache_dir(const std::string& dir);

    /// Check if a cached response is still fresh
    bool is_fresh(const std::string& cache_key,
                  std::chrono::seconds max_age = std::chrono::seconds(300));

    /// Get a cached response
    std::optional<std::string> get_cached(const std::string& cache_key);

    /// Store a response in the cache
    void set_cached(const std::string& cache_key, const std::string& response);

    /// Fetch with caching (return cached if fresh, otherwise fetch and cache)
    std::optional<std::string> fetch_cached(std::function<std::optional<std::string>()> fetcher,
                                              const std::string& cache_key);

    /// Clear the cache
    void clear();

    const RegistryClient& client() const { return client_; }
    RegistryClient& client() { return client_; }

private:
    RegistryClient client_;
    std::string cache_dir_;
    std::unordered_map<std::string,
        std::pair<std::chrono::system_clock::time_point, std::string>> memory_cache_;
};

// ============================================================
// PyPI client — high-level API for interacting with PyPI
// ============================================================
class PypiClient {
public:
    PypiClient() = default;

    /// Fetch available versions for a package
    std::vector<std::string> fetch_package_versions(const std::string& package_name);

    /// Fetch available files (wheels, sdists) for a package version
    std::vector<dist::File> fetch_version_files(const std::string& package_name,
                                                   const std::string& version);

    /// Find the best matching wheel for the current platform
    std::optional<dist::File> find_best_wheel(const std::string& package_name,
                                                const std::string& version);

    /// Download a distribution file to the cache
    std::optional<std::string> download_dist(const dist::File& file,
                                               const std::string& dest_dir);

private:
    CachedClient cached_client_;
    std::string index_url_{"https://pypi.org/simple/"};
};

// ============================================================
// Flat index — parse and query a PEP 503 simple index
// ============================================================
class FlatIndex {
public:
    FlatIndex() = default;

    /// Parse a PEP 503 simple index page
    static FlatIndex parse(std::string_view html);

    /// Get all package links from the index
    const std::vector<std::pair<std::string, std::string>>& packages() const { return packages_; }

    /// Find a package's download URLs
    std::vector<std::string> find_package_urls(const std::string& package_name) const;

private:
    std::vector<std::pair<std::string, std::string>> packages_;  // (name, url)
};

// ============================================================
// Connectivity check
// ============================================================
class Connectivity {
public:
    /// Check if we can reach PyPI
    static bool check_pypi(std::chrono::seconds timeout = std::chrono::seconds(10));

    /// Check if a specific URL is reachable
    static bool check_url(const std::string& url,
                          std::chrono::seconds timeout = std::chrono::seconds(10));

    /// Check if offline mode is forced
    static bool is_offline();
};

} // namespace yv::client
