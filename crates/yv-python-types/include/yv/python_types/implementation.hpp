#pragma once

// yv-python-types: имена реализаций Python (CPython, PyPy, GraalPy, Pyodide)
// Паритет с upstream uv-python-types/src/implementation.rs
// Пространство имён: yv::python

#include <compare>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace yv::python {

/// Ошибка разбора имени реализации Python.
struct ImplementationError : public std::runtime_error {
    std::string unknown_implementation;

    explicit ImplementationError(std::string name)
        : std::runtime_error("Unknown Python implementation `" + name + "`")
        , unknown_implementation(std::move(name)) {}
};

/// Имя реализации Python.
/// Порядок объявления точно повторяет upstream (Pyodide < GraalPy < PyPy < CPython),
/// чтобы сохранялось естественное упорядочивание ключей установок.
enum class ImplementationName : uint8_t {
    Pyodide = 0,
    GraalPy = 1,
    PyPy = 2,
    CPython = 3,
};

/// Разбор имени реализации (поддерживает полное и сокращённое имя без учёта регистра).
/// Возвращает ошибку с точным сообщением upstream.
std::variant<ImplementationName, ImplementationError> parse_implementation_name(std::string_view s);

/// Строковое представление реализации (Display).
std::string to_string(ImplementationName impl);

/// Сравнение реализаций (совпадает с порядком enum).
std::strong_ordering compare_implementation(ImplementationName a, ImplementationName b);

/// Полное имя реализации (`cpython`, `pypy`, `graalpy`, `pyodide`).
std::string_view implementation_long_name(ImplementationName impl);

/// Сокращённое имя реализации (`cp`, `pp`, `gp`, для Pyodide — std::nullopt).
std::optional<std::string_view> implementation_short_name(ImplementationName impl);

/// Pretty-имя для отображения (`CPython`, `PyPy`, `GraalPy`, `Pyodide`).
std::string_view implementation_pretty(ImplementationName impl);

/// Имя исполняемого файла в дистрибутивах реализации (`python`, `pypy`, `graalpy`, `python`).
std::string_view implementation_executable_name(ImplementationName impl);

/// Имя, используемое при установке исполняемого файла в каталог bin (`pyodide` для Pyodide).
std::string_view implementation_executable_install_name(ImplementationName impl);

/// Все известные реализации в порядке upstream `iter_all`.
std::vector<ImplementationName> all_implementation_names();

/// Имена исполняемых файлов по умолчанию для данной реализации.
std::vector<std::string> implementation_default_executable_names(ImplementationName impl);

/// Разборное (терпимое) имя реализации: известная реализация или произвольная строка.
class LenientImplementationName {
public:
    LenientImplementationName() : data_(ImplementationName::CPython) {}

    static LenientImplementationName known(ImplementationName impl) { return LenientImplementationName(impl); }
    static LenientImplementationName unknown(std::string name) {
        return LenientImplementationName(std::move(name));
    }

    /// Разобрать строку: при успехе Known, иначе Unknown(строка как есть).
    static LenientImplementationName parse(std::string_view s);

    bool is_known() const noexcept { return std::holds_alternative<ImplementationName>(data_); }
    bool is_unknown() const noexcept { return std::holds_alternative<std::string>(data_); }

    /// Извлечь известную реализацию (только при is_known()).
    ImplementationName known_value() const { return std::get<ImplementationName>(data_); }

    /// Извлечь неизвестное имя (только при is_unknown()).
    const std::string& unknown_name() const { return std::get<std::string>(data_); }

    /// Строковое имя по умолчанию: long_name() для Known, исходная строка для Unknown.
    std::string_view long_name() const;

    /// Pretty-имя: pretty() для Known, исходная строка для Unknown.
    std::string_view pretty() const;

    /// Имя для установки исполняемого файла (`pyodide` / `python` / `pypy` / `graalpy` / unknown).
    std::string_view executable_install_name() const;

    /// Отображаемое представление: long_name() для Known, нижний регистр для Unknown.
    std::string to_string() const;

    /// Попытаться преобразовать в ImplementationName.
    std::variant<ImplementationName, ImplementationError> into_implementation() const;

    /// Полное упорядочивание, совпадающее с upstream (Unknown < Known).
    std::strong_ordering operator<=>(const LenientImplementationName& other) const;
    bool operator==(const LenientImplementationName& other) const;

private:
    explicit LenientImplementationName(ImplementationName impl) : data_(impl) {}
    explicit LenientImplementationName(std::string name) : data_(std::move(name)) {}

    std::variant<ImplementationName, std::string> data_;
};

} // namespace yv::python

namespace std {

template <>
struct hash<yv::python::ImplementationName> {
    std::size_t operator()(yv::python::ImplementationName impl) const noexcept {
        return std::hash<uint8_t>{}(static_cast<uint8_t>(impl));
    }
};

template <>
struct hash<yv::python::LenientImplementationName> {
    std::size_t operator()(const yv::python::LenientImplementationName& name) const noexcept {
        if (name.is_known()) {
            std::size_t h = std::hash<uint8_t>{}(0);
            std::size_t v = std::hash<yv::python::ImplementationName>{}(name.known_value());
            return h ^ (v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2));
        }
        std::size_t h = std::hash<uint8_t>{}(1);
        std::size_t v = std::hash<std::string>{}(name.unknown_name());
        return h ^ (v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2));
    }
};

} // namespace std
