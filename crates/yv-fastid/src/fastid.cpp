#include "yv/fastid.hpp"

#include <cstring>
#include <string>

namespace yv {

static constexpr std::string_view ALPHABET_STR = Id::alphabet();
static constexpr uint8_t MASK = 63;

Id Id::generate() {
    std::array<uint8_t, 16> raw{};
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint8_t> dist(0, 255);

    for (std::size_t i = 0; i < 16; ++i) {
        raw[i] = dist(gen);
    }

    return Id(reduce(raw));
}

std::optional<Id> Id::from_string(std::string_view s) {
    if (s.size() != 16) {
        return std::nullopt;
    }

    std::array<char, 16> data{};
    for (std::size_t i = 0; i < 16; ++i) {
        char c = s[i];
        if (ALPHABET_STR.find(c) == std::string_view::npos) {
            return std::nullopt;
        }
        data[i] = c;
    }

    return Id(data);
}

std::array<char, 16> Id::reduce(const std::array<uint8_t, 16>& raw) {
    std::array<char, 16> result{};
    for (std::size_t i = 0; i < 16; ++i) {
        result[i] = ALPHABET_STR[raw[i] & MASK];
    }
    return result;
}

} // namespace yv
