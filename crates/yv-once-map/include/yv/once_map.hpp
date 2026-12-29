#pragma once

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace yv {

/// Исключение при попытке ожидания незарегистрированной задачи.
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

/// Состояние одной записи: ожидание (condition_variable) или заполненное значение.
template <typename V>
struct OnceEntry {
    std::mutex mtx;
    std::condition_variable cv;
    bool ready{false};
    std::optional<V> value;

    OnceEntry() = default;

    void fill(V v) {
        {
            std::lock_guard<std::mutex> lk(mtx);
            value = std::move(v);
            ready = true;
        }
        cv.notify_all();
    }

    V wait_for_value() {
        std::unique_lock<std::mutex> lk(mtx);
        cv.wait(lk, [this] { return ready; });
        return *value;
    }

    std::optional<V> try_get() const {
        std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(mtx));
        if (ready) {
            return value;
        }
        return std::nullopt;
    }
};

} // namespace detail

/// Конкурентная карта, выполняющая задачу один раз с мемоизацией результата (аналог uv-once-map).
template <typename K, typename V>
class ConcurrentOnceMap {
public:
    ConcurrentOnceMap() = default;

    ConcurrentOnceMap(ConcurrentOnceMap&& other) noexcept {
        std::unique_lock<std::shared_mutex> lk(other.mutex_);
        map_ = std::move(other.map_);
    }

    ConcurrentOnceMap& operator=(ConcurrentOnceMap&& other) noexcept {
        if (this != &other) {
            std::scoped_lock lk(mutex_, other.mutex_);
            map_ = std::move(other.map_);
        }
        return *this;
    }

    ConcurrentOnceMap(const ConcurrentOnceMap&) = delete;
    ConcurrentOnceMap& operator=(const ConcurrentOnceMap&) = delete;

    /// Зарегистрировать намерение выполнить задачу для `key`.
    bool register_key(const K& key) {
        std::unique_lock<std::shared_mutex> lock(mutex_);
        if (map_.find(key) != map_.end()) {
            return false;
        }
        map_[key] = std::make_shared<detail::OnceEntry<V>>();
        return true;
    }

    /// Алиас upstream OnceMap::register.
    bool register_entry_key(const K& key) { return register_key(key); }

    /// Зарегистрировать задачу или дождаться результата, если она уже запущена.
    std::optional<V> register_or_wait(const K& key) {
        std::shared_ptr<detail::OnceEntry<V>> entry;

        {
            std::unique_lock<std::shared_mutex> lock(mutex_);
            auto it = map_.find(key);
            if (it != map_.end()) {
                entry = it->second;
                auto maybe_val = entry->try_get();
                if (maybe_val.has_value()) {
                    return maybe_val;
                }
            } else {
                map_[key] = std::make_shared<detail::OnceEntry<V>>();
                return std::nullopt;
            }
        }

        return entry->wait_for_value();
    }

    /// Завершить задачу и записать результат.
    void done(const K& key, V value) {
        std::shared_ptr<detail::OnceEntry<V>> entry;

        {
            std::unique_lock<std::shared_mutex> lock(mutex_);
            auto it = map_.find(key);
            if (it == map_.end()) {
                entry = std::make_shared<detail::OnceEntry<V>>();
                map_[key] = entry;
            } else {
                entry = it->second;
            }
        }

        entry->fill(std::move(value));
    }

    /// Дождаться результата (блокирующий).
    V wait(const K& key) {
        auto result = register_or_wait(key);
        if (result.has_value()) {
            return *result;
        }
        throw UnregisteredTask<K>(key);
    }

    /// Получить результат уже завершённой задачи, если есть.
    std::optional<V> get(const K& key) const {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        auto it = map_.find(key);
        if (it == map_.end()) {
            return std::nullopt;
        }
        return it->second->try_get();
    }

    /// Удалить и вернуть результат задачи, если присутствует.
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

    /// Проверить наличие записи в карте (аналог RegisteredOnceMap::get_registered).
    bool contains(const K& key) const {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        return map_.find(key) != map_.end();
    }

private:
    mutable std::shared_mutex mutex_;
    std::unordered_map<K, std::shared_ptr<detail::OnceEntry<V>>> map_;
};

/// Псевдоним для совместимости с uv_once_map::OnceMap.
template <typename K, typename V>
using OnceMap = ConcurrentOnceMap<K, V>;

} // namespace yv
