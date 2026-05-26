#pragma once
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>

namespace yv {

/// Thrown when attempting to wait on a key that was never registered.
template <typename K>
class UnregisteredTask : public std::runtime_error {
public:
    explicit UnregisteredTask(const K& key)
        : std::runtime_error("Attempted to wait on an unregistered task")
        , key_(key) {}

    const K& key() const { return key_; }

private:
    K key_;
};

namespace detail {

/// Per-entry state: either waiting (with a condition variable) or filled (with value).
template <typename V>
struct OnceEntry {
    std::mutex mtx;
    std::condition_variable cv;
    bool ready{false};
    std::optional<V> value;

    OnceEntry() = default;

    // Set the value and notify all waiters
    void fill(V v) {
        {
            std::lock_guard<std::mutex> lk(mtx);
            value = std::move(v);
            ready = true;
        }
        cv.notify_all();
    }

    // Block until the value is ready, then return it
    V wait_for_value() {
        std::unique_lock<std::mutex> lk(mtx);
        cv.wait(lk, [this] { return ready; });
        return *value;
    }

    // Try to get the value without blocking
    std::optional<V> try_get() {
        std::lock_guard<std::mutex> lk(mtx);
        if (ready) {
            return value;
        }
        return std::nullopt;
    }
};

} // namespace detail

/// A concurrent map that runs tasks only once and memoizes results.
///
/// When multiple callers attempt the same key in parallel, only one runs the task;
/// the others block until the result is available.
///
/// K must be hashable, equality-comparable, and copyable.
/// V must be copyable (returned by value from get/wait).
template <typename K, typename V>
class ConcurrentOnceMap {
public:
    ConcurrentOnceMap() = default;

    /// Register intent to start a job for `key`.
    ///
    /// Returns true if you should start the job and call done() afterwards.
    /// Returns false if the job is already registered/in-progress; call wait() instead.
    bool register_key(const K& key) {
        std::unique_lock<std::shared_mutex> lock(mutex_);
        if (map_.contains(key)) {
            return false;
        }
        map_[key] = std::make_shared<detail::OnceEntry<V>>();
        return true;
    }

    /// Register intent to start a job, or wait for its result if already started.
    ///
    /// Returns std::nullopt if the job needs to be started (caller must call done()).
    /// Returns the cached value if already computed.
    /// Blocks if the job is in progress.
    std::optional<V> register_or_wait(const K& key) {
        std::shared_ptr<detail::OnceEntry<V>> entry;

        {
            std::unique_lock<std::shared_mutex> lock(mutex_);
            auto it = map_.find(key);
            if (it != map_.end()) {
                entry = it->second;
                // Fast path: check if already filled (without extra wait)
                auto maybe_val = entry->try_get();
                if (maybe_val.has_value()) {
                    return maybe_val;
                }
                // Fall through to wait below
            } else {
                // Insert a waiting entry — caller must call done()
                map_[key] = std::make_shared<detail::OnceEntry<V>>();
                return std::nullopt;
            }
        }

        // Wait for the entry to be filled.
        // The entry's condition_variable will wake us when done() is called.
        return entry->wait_for_value();
    }

    /// Submit the result of a job previously registered with register_key().
    void done(const K& key, V value) {
        std::shared_ptr<detail::OnceEntry<V>> entry;

        {
            std::unique_lock<std::shared_mutex> lock(mutex_);
            auto it = map_.find(key);
            if (it == map_.end()) {
                // Key was never registered — create entry and fill anyway
                entry = std::make_shared<detail::OnceEntry<V>>();
                map_[key] = entry;
            } else {
                entry = it->second;
            }
        }

        entry->fill(std::move(value));
    }

    /// Wait for the result of a job that is (or will be) running.
    ///
    /// Throws UnregisteredTask<K> if the key was never registered and done()
    /// is never called. Blocks until done() is called.
    V wait(const K& key) {
        auto result = register_or_wait(key);
        if (result.has_value()) {
            return *result;
        }
        throw UnregisteredTask<K>(key);
    }

    /// Return the result of a previous job, if already completed.
    std::optional<V> get(const K& key) const {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        auto it = map_.find(key);
        if (it == map_.end()) {
            return std::nullopt;
        }
        return it->second->try_get();
    }

    /// Remove and return the result of a previous job, if any.
    std::optional<V> remove(const K& key) {
        std::unique_lock<std::shared_mutex> lock(mutex_);
        auto it = map_.find(key);
        if (it == map_.end()) {
            return std::nullopt;
        }
        auto entry = it->second;
        auto result = entry->try_get();
        map_.erase(it);
        return result;
    }

private:
    mutable std::shared_mutex mutex_;
    std::unordered_map<K, std::shared_ptr<detail::OnceEntry<V>>> map_;
};

} // namespace yv
