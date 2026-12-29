#pragma once

// yv-pypi-types: хеширование дистрибутивов (порт uv-pypi-types::simple_json::Hashes / HashAlgorithm / HashDigest)
// Пространство имён: yv::pypi

#include "yv/small_string.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

namespace yv::pypi {

// ============================================================================
// HashError
// ============================================================================

struct HashError : std::runtime_error {
    enum class Kind : uint8_t {
        UnsupportedHashAlgorithm,
        InvalidLength,
        InvalidHex,
        InvalidFragment,
        InvalidFormat,
        IoError,
        OpenSslError,
    };

    Kind kind{Kind::InvalidFormat};
    std::string value;

    HashError(Kind k, const std::string& msg, std::string val = {})
        : std::runtime_error(msg), kind(k), value(std::move(val)) {}
};

// ============================================================================
// HashAlgorithm
// ============================================================================

/// Поддерживаемые алгоритмы хеширования дистрибутивов.
enum class HashAlgorithm : uint8_t {
    Md5,
    Sha256,
    Sha384,
    Sha512,
    Blake2b,
    Blake2b256 = Blake2b,
};

/// Псевдоним для паритета с апстрим `HashAlgorithm::Blake2b256`.
inline constexpr HashAlgorithm Blake2b256 = HashAlgorithm::Blake2b;

/// Строковое представление имени алгоритма (`md5`, `sha256`, `sha384`, `sha512`, `blake2b`).
std::string_view to_string(HashAlgorithm algo);
inline std::string_view hash_algorithm_str(HashAlgorithm algo) { return to_string(algo); }

/// Размер дайджеста в байтах для алгоритма.
std::size_t digest_size_bytes(HashAlgorithm algo);

/// Разбор имени алгоритма из строки.
std::variant<HashAlgorithm, HashError> parse_hash_algorithm(std::string_view s);

/// Алгоритмы в порядке предпочтения (SHA-512, SHA-384, SHA-256, BLAKE2b, MD5).
const std::vector<HashAlgorithm>& preferred_hash_algorithms();

/// Потоковый вывод имени алгоритма.
std::ostream& operator<<(std::ostream& os, HashAlgorithm algo);

// ============================================================================
// HashDigest
// ============================================================================

/// Валидированный дайджест: алгоритм + шестнадцатеричная строка в нижнем регистре.
class HashDigest {
public:
    HashDigest() = default;
    HashDigest(HashAlgorithm algorithm, std::string hex_lower);

    /// Разбор строки формата `algorithm=hexdigest` (или `#algorithm=hexdigest`).
    static HashDigest parse(std::string_view input);
    static std::variant<HashDigest, HashError> try_parse(std::string_view input);

    /// Разбор значения фрагмента URL вида `sha256=abc...`.
    static HashDigest parse_fragment(std::string_view fragment);

    /// Извлечь поддерживаемый хеш из фрагмента URL, игнорируя прочие параметры.
    static std::optional<HashDigest> parse_url_fragment(std::string_view fragment);

    /// Создать дайджест из сырых байт, закодировав их в lowercase hex.
    static HashDigest from_bytes(HashAlgorithm algorithm,
                                 std::span<const uint8_t> bytes);

    /// Создать дайджест из hex-строки с проверкой длины и символов.
    static HashDigest from_hex(HashAlgorithm algorithm, std::string_view hex);

    HashAlgorithm algorithm() const noexcept { return algorithm_; }
    const std::string& digest() const noexcept { return digest_; }
    std::string_view digest_view() const noexcept { return digest_; }

    /// Декодировать hex-дайджест в сырые байты.
    std::vector<uint8_t> decode() const;

    /// Формат `algorithm=digest`.
    std::string to_string() const;

    /// Вычислить хеш буфера и сравнить с данным дайджестом.
    bool verify_bytes(std::span<const uint8_t> data) const;
    bool verify_bytes(std::string_view data) const;

    /// Вычислить хеш файла через OpenSSL EVP и сравнить с данным дайджестом.
    bool verify_file(const std::filesystem::path& path) const;

    /// Вычислить сырой хеш буфера заданным алгоритмом.
    static std::vector<uint8_t> compute_bytes(HashAlgorithm algorithm,
                                              std::span<const uint8_t> data);

    /// Вычислить сырой хеш файла заданным алгоритмом через OpenSSL EVP.
    static std::vector<uint8_t> compute_file(HashAlgorithm algorithm,
                                             const std::filesystem::path& path);

    bool operator==(const HashDigest& other) const = default;
    std::strong_ordering operator<=>(const HashDigest& other) const = default;

private:
    HashAlgorithm algorithm_{HashAlgorithm::Sha256};
    std::string digest_;
};

std::ostream& operator<<(std::ostream& os, const HashDigest& digest);

// ============================================================================
// HashDigests
// ============================================================================

/// Набор хеш-дайджестов (порт `HashDigests`).
class HashDigests {
public:
    HashDigests() = default;
    explicit HashDigests(std::vector<HashDigest> digests)
        : digests_(std::move(digests)) {}

    bool is_empty() const noexcept { return digests_.empty(); }
    bool empty() const noexcept { return digests_.empty(); }
    std::size_t len() const noexcept { return digests_.size(); }
    std::size_t size() const noexcept { return digests_.size(); }

    const std::vector<HashDigest>& iter() const noexcept { return digests_; }
    std::vector<HashDigest>::const_iterator begin() const noexcept { return digests_.begin(); }
    std::vector<HashDigest>::const_iterator end() const noexcept { return digests_.end(); }

    void push(HashDigest digest) { digests_.push_back(std::move(digest)); }

    /// Проверить наличие дайджеста с заданным алгоритмом.
    bool has_algorithm(HashAlgorithm algo) const;

    /// Проверить наличие точного дайджеста.
    bool contains(const HashDigest& digest) const;

    /// Совпадает ли хотя бы один ожидаемый дайджест с фактическими.
    static bool matches(const HashDigests& expected,
                        const std::vector<HashDigest>& actual);

    /// Создать `HashDigests` из структуры `Hashes` Simple API.
    static HashDigests from_simple_hashes(const std::map<std::string, std::string>& hashes);

    /// Преобразовать в словарь Simple API (имя алгоритма -> hex).
    std::map<std::string, std::string> to_map() const;

    const std::vector<HashDigest>& digests() const noexcept { return digests_; }

    bool operator==(const HashDigests& other) const = default;

private:
    std::vector<HashDigest> digests_;
};

// ============================================================================
// Hashes (PEP 691 / PEP 610)
// ============================================================================

/// Структура хешей Simple API / direct_url.json с фиксированными слотами по алгоритмам.
struct Hashes {
    std::optional<SmallString> md5;
    std::optional<SmallString> sha256;
    std::optional<SmallString> sha384;
    std::optional<SmallString> sha512;
    std::optional<SmallString> blake2b;

    bool is_empty() const noexcept {
        return !md5.has_value() && !sha256.has_value() && !sha384.has_value() &&
               !sha512.has_value() && !blake2b.has_value();
    }

    std::size_t len() const noexcept {
        return static_cast<std::size_t>(md5.has_value()) +
               static_cast<std::size_t>(sha256.has_value()) +
               static_cast<std::size_t>(sha384.has_value()) +
               static_cast<std::size_t>(sha512.has_value()) +
               static_cast<std::size_t>(blake2b.has_value());
    }

    bool empty() const noexcept { return is_empty(); }

    /// Получить hex-дайджест для алгоритма, если он задан.
    std::optional<std::string_view> get(std::string_view algorithm) const;

    /// Вставить дайджест в соответствующий слот.
    void insert(HashDigest digest);

    /// Итерация по всем непустым `(algorithm_name, hex_digest)`.
    std::vector<std::pair<std::string_view, std::string_view>> items() const;

    /// Разбор одиночного фрагмента хеша `algo=hex` в `Hashes`.
    static Hashes parse_fragment(std::string_view fragment);

    /// Разбор фрагмента URL (игнорируя прочие параметры).
    static std::optional<Hashes> parse_url_fragment(std::string_view fragment);

    /// Разбор строки `algo=hex`.
    static Hashes parse(std::string_view s);

    /// Преобразовать в `HashDigests`.
    HashDigests to_hash_digests() const;

    /// Сериализация в JSON-объект `{ "sha256": "...", ... }`.
    nlohmann::json to_json() const;

    /// Десериализация из JSON-объекта (также принимает массив `{algo, digest}`).
    static Hashes from_json(const nlohmann::json& j);

    bool operator==(const Hashes& other) const = default;
};

} // namespace yv::pypi

namespace std {
template <>
struct hash<yv::pypi::HashAlgorithm> {
    size_t operator()(yv::pypi::HashAlgorithm a) const noexcept {
        return std::hash<uint8_t>{}(static_cast<uint8_t>(a));
    }
};

template <>
struct hash<yv::pypi::HashDigest> {
    size_t operator()(const yv::pypi::HashDigest& d) const noexcept {
        size_t h1 = std::hash<uint8_t>{}(static_cast<uint8_t>(d.algorithm()));
        size_t h2 = std::hash<std::string_view>{}(d.digest_view());
        return h1 ^ (h2 * 0x9e3779b97f4a7c15ULL);
    }
};
} // namespace std
