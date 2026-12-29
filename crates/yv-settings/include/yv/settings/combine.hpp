#pragma once

// yv-settings/combine.hpp: правила слияния параметров конфигурации по уровням
// (порт uv-settings::combine с сохранением семантики Cargo config.toml).
// Высокоприоритетные значения (self) имеют приоритет над списком other,
// элементы векторов из self размещаются раньше элементов из other.

#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace yv::settings {

/// Интерфейс слияния двух значений с приоритетом `self`.
template <typename T>
struct Combine {
    /// Слить `self` (высший приоритет) с `other` (низший приоритет).
    static T combine(T self, const T& other);
};

/// Объединить два std::optional: при наличии обоих применяет комбинатор,
/// иначе возвращает существующее значение или std::nullopt.
template <typename T, typename Combiner>
std::optional<T> combine_opt(std::optional<T> lhs,
                             const std::optional<T>& rhs,
                             Combiner&& combiner) {
    if (lhs.has_value() && rhs.has_value()) {
        return combiner(std::move(*lhs), *rhs);
    }
    if (lhs.has_value()) {
        return lhs;
    }
    return rhs;
}

/// Объединить два std::optional значений, где `self` просто перекрывает `other`.
template <typename T>
std::optional<T> combine_opt_override(std::optional<T> lhs,
                                      const std::optional<T>& rhs) {
    if (lhs.has_value()) {
        return lhs;
    }
    return rhs;
}

/// Объединить два std::optional<vector<T>>: элементы из `self` идут раньше элементов из `other`.
template <typename T>
std::optional<std::vector<T>> combine_opt_vec(std::optional<std::vector<T>> lhs,
                                              const std::optional<std::vector<T>>& rhs) {
    if (lhs.has_value() && rhs.has_value()) {
        lhs->insert(lhs->end(), rhs->begin(), rhs->end());
        return lhs;
    }
    if (lhs.has_value()) {
        return lhs;
    }
    return rhs;
}

/// Объединить два std::optional<map<K, vector<V>>>: для каждого ключа
/// значения из `self` ставятся раньше значений из `other`.
template <typename K, typename V>
std::optional<std::map<K, std::vector<V>>> combine_opt_map_vec(
    std::optional<std::map<K, std::vector<V>>> lhs,
    const std::optional<std::map<K, std::vector<V>>>& rhs) {
    if (lhs.has_value() && rhs.has_value()) {
        for (const auto& [key, values] : *rhs) {
            auto& target = (*lhs)[key];
            target.insert(target.end(), values.begin(), values.end());
        }
        return lhs;
    }
    if (lhs.has_value()) {
        return lhs;
    }
    return rhs;
}

/// Объединить два std::optional<map<K, V>> с приоритетом ключей из `self`
/// (существующие ключи в `self` не перезаписываются).
template <typename K, typename V>
std::optional<std::map<K, V>> combine_opt_map_prefer_lhs(
    std::optional<std::map<K, V>> lhs,
    const std::optional<std::map<K, V>>& rhs) {
    if (lhs.has_value() && rhs.has_value()) {
        for (const auto& [key, value] : *rhs) {
            lhs->emplace(key, value);
        }
        return lhs;
    }
    if (lhs.has_value()) {
        return lhs;
    }
    return rhs;
}

/// Объединить два std::optional<map<K, V>>, где `lhs` перезаписывает `rhs`
/// при совпадении ключей (используется, например, для config-settings).
template <typename K, typename V>
std::optional<std::map<K, V>> combine_opt_map_override(
    std::optional<std::map<K, V>> lhs,
    const std::optional<std::map<K, V>>& rhs) {
    if (lhs.has_value() && rhs.has_value()) {
        for (const auto& [key, value] : *rhs) {
            (*lhs)[key] = value;
        }
        return lhs;
    }
    if (lhs.has_value()) {
        return lhs;
    }
    return rhs;
}

/// Объединить два std::map<K, vector<V>>: значения `lhs` идут первыми.
template <typename K, typename V>
std::map<K, std::vector<V>> combine_map_vec(const std::map<K, std::vector<V>>& lhs,
                                            const std::map<K, std::vector<V>>& rhs) {
    std::map<K, std::vector<V>> out = lhs;
    for (const auto& [key, values] : rhs) {
        auto& target = out[key];
        target.insert(target.end(), values.begin(), values.end());
    }
    return out;
}

/// Объединить два вектора: элементы `lhs` размещаются раньше элементов `rhs`.
template <typename T>
std::vector<T> combine_vec(const std::vector<T>& lhs, const std::vector<T>& rhs) {
    std::vector<T> out = lhs;
    out.insert(out.end(), rhs.begin(), rhs.end());
    return out;
}

/// Объединить два map<K, V> с приоритетом `lhs` (дубликаты ключей не перезаписываются).
template <typename K, typename V>
std::map<K, V> combine_map(const std::map<K, V>& lhs, const std::map<K, V>& rhs) {
    std::map<K, V> out = lhs;
    for (const auto& [key, value] : rhs) {
        out.emplace(key, value);
    }
    return out;
}

} // namespace yv::settings
