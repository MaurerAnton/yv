#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <ostream>
#include <random>
#include <string>
#include <string_view>

namespace yv {

/// Уникальный идентификатор: 16 символов из 64-символьного алфавита (96 бит энтропии).
/// Совместимость с crates/uv-fastid.
class Id {
public:
    /// 64-символьный алфавит (nanoid).
    static constexpr std::string_view alphabet() {
        return "_-0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    }

    /// Сгенерировать Id с криптостойким затравленным RNG.
    static Id generate();

    /// Алиас для соответствия upstream uv_fastid::Id::secure().
    static Id secure() { return generate(); }

    /// Разобрать Id из строки. Возвращает std::nullopt при неверной длине или алфавите.
    static std::optional<Id> from_string(std::string_view s);

    /// Алиас для соответствия upstream FromStr.
    static std::optional<Id> from_str(std::string_view s) { return from_string(s); }

    /// Сконструировать пустой Id (все подчёркивания).
    Id() noexcept : data_(init_empty()) {}

    /// Проверить, является ли строка валидным Id.
    static bool is_valid(std::string_view s) {
        return from_string(s).has_value();
    }

    /// Представление как string_view.
    std::string_view str() const noexcept {
        return std::string_view(data_.data(), data_.size());
    }

    /// Преобразование в std::string.
    std::string to_string() const {
        return std::string(data_.begin(), data_.end());
    }

    /// Неявное преобразование в std::string.
    operator std::string() const {
        return to_string();
    }

    /// Доступ к сырому массиву символов.
    const std::array<char, 16>& bytes() const noexcept { return data_; }

    /// Размер: всегда 16.
    static constexpr std::size_t size() noexcept { return 16; }

    /// Операторы сравнения.
    auto operator<=>(const Id&) const = default;

private:
    static constexpr std::array<char, 16> init_empty() noexcept {
        std::array<char, 16> arr{};
        arr.fill('_');
        return arr;
    }

    /// Преобразовать 16 случайных байт в 16 символов алфавита.
    static std::array<char, 16> reduce(const std::array<uint8_t, 16>& raw);

    explicit Id(std::array<char, 16> data) noexcept : data_(data) {}

    std::array<char, 16> data_;
};

/// Вывод в поток.
inline std::ostream& operator<<(std::ostream& os, const Id& id) {
    os << id.str();
    return os;
}

} // namespace yv

template <>
struct std::hash<yv::Id> {
    std::size_t operator()(const yv::Id& id) const noexcept {
        return std::hash<std::string_view>{}(id.str());
    }
};
