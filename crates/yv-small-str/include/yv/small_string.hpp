#pragma once
#include <compare>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

namespace yv {

/// Оптимизированный неизменяемый идентификатор (аналог uv-small-str SmallString).
class SmallString {
public:
    SmallString() = default;
    SmallString(std::string s) : data_(std::move(s)) {}
    SmallString(std::string_view s) : data_(s) {}
    SmallString(const char* s) : data_(s ? s : "") {}

    /// Создать строку длины `length` с инициализацией через колбэк (аналог SmallString::init_with).
    template <typename Fn>
    static SmallString init_with(std::size_t length, Fn&& initializer) {
        std::string buf(length, '\0');
        initializer(static_cast<void*>(buf.data()), length);
        return SmallString(std::move(buf));
    }

    // Доступ
    const std::string& str() const { return data_; }
    const char* c_str() const { return data_.c_str(); }
    std::size_t size() const { return data_.size(); }
    std::size_t length() const { return data_.size(); }
    bool empty() const { return data_.empty(); }

    operator std::string_view() const { return data_; }
    std::string_view as_str() const { return data_; }

    // Сравнение
    auto operator<=>(const SmallString& other) const = default;
    bool operator==(const SmallString& other) const = default;

    friend struct std::hash<SmallString>;

private:
    std::string data_;
};

} // namespace yv

namespace std {
template<>
struct hash<yv::SmallString> {
    size_t operator()(const yv::SmallString& s) const noexcept {
        return std::hash<std::string>{}(s.data_);
    }
};
} // namespace std
