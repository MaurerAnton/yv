#pragma once

// yv-python-types: PythonVersion, PythonVariant и версии сборок
// Паритет с upstream uv-python-types/src/python_version.rs и request.rs (PythonVariant)
// Пространство имён: yv::python

#include "yv/pep440.hpp"
#include "yv/python_types/implementation.hpp"

#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace yv::python {

// ============================================================================
// PythonVariant
// ============================================================================

/// Вариант сборки интерпретатора Python.
/// Порядок объявления повторяет upstream uv-python-types.
enum class PythonVariant : uint8_t {
    Default = 0,
    Debug = 1,
    Freethreaded = 2,
    FreethreadedDebug = 3,
    Gil = 4,
    GilDebug = 5,
};

/// Суффикс исполняемого файла (`t` для python3.13t, `d` для debug, `td` для freethreaded debug).
std::string_view variant_executable_suffix(PythonVariant variant);

/// Суффикс для отображения (`+debug`, `+freethreaded`, `+freethreaded+debug`, `+gil`, `+gil+debug`).
std::string_view variant_display_suffix(PythonVariant variant);

/// Суффикс библиотеки (`t` для freethreaded, пусто для остальных).
std::string_view variant_lib_suffix(PythonVariant variant);

bool variant_is_freethreaded(PythonVariant variant);
bool variant_is_debug(PythonVariant variant);

/// Разбор варианта (`t`/`freethreaded`, `d`/`debug`, `td`/`freethreaded+debug`, `gil`, `gil+debug`, "").
std::optional<PythonVariant> parse_python_variant(std::string_view s);

/// Строковое представление варианта (как Display в upstream).
std::string variant_to_string(PythonVariant variant);

// ============================================================================
// PythonVersion
// ============================================================================

/// Ошибка чтения версии сборки из переменной окружения.
struct BuildVersionError : public std::runtime_error {
    std::string variable;
    BuildVersionError(std::string var, const std::string& msg)
        : std::runtime_error("`" + var + "` is not valid unicode: " + msg)
        , variable(std::move(var)) {}
};

/// Версия Python с сохранением исходного (verbatim) строкового представления.
/// Паритет с upstream `PythonVersion(StringVersion)`.
class PythonVersion {
public:
    PythonVersion() : raw_("0.0.0"), version_{std::vector<uint64_t>{0, 0, 0}} {}

    /// Конструктор из разобранной версии PEP 440.
    explicit PythonVersion(yv::Version version);

    /// Конструктор из verbatim-строки и разобранной версии (аналог StringVersion).
    PythonVersion(std::string raw, yv::Version version);

    /// Разобрать версию Python из строки. Возвращает ошибку с сообщением upstream.
    static std::variant<PythonVersion, std::string> parse(std::string_view s);

    /// Построить версию из известных компонентов (major, minor, patch, prerelease).
    static PythonVersion from_components(uint8_t major, uint8_t minor, uint8_t patch,
                                         std::optional<yv::Prerelease> prerelease = std::nullopt);

    /// Исходная verbatim-строка версии.
    const std::string& raw() const noexcept { return raw_; }

    /// Полная разобранная версия PEP 440.
    const yv::Version& version() const noexcept { return version_; }
    const yv::Version& to_version() const noexcept { return version_; }

    /// Major-версия.
    uint8_t major() const;

    /// Minor-версия.
    uint8_t minor() const;

    /// Patch-версия, если указана.
    std::optional<uint8_t> patch() const;

    /// Пара (major, minor).
    std::pair<uint8_t, uint8_t> major_minor() const { return {major(), minor()}; }

    /// Пре-релизная метка, если есть.
    std::optional<yv::Prerelease> pre() const noexcept { return version_.pre(); }

    /// Post-релизная метка, если есть.
    std::optional<uint64_t> post() const noexcept { return version_.post(); }

    /// Версия для маркера `python_version` (только major.minor, например `3.12`).
    yv::Version python_version() const;

    /// Версия для маркера `python_full_version` (major.minor.patch + pre + post, например `3.12.0b1`).
    yv::Version python_full_version() const;

    /// Возвращает true, если для данной версии free-threading является режимом по умолчанию
    /// (Python 3.15+, согласно PEP 779 / upstream uv).
    bool is_free_threaded_default() const noexcept {
        return major() > 3 || (major() == 3 && minor() >= 15);
    }

    /// Verbatim-строковое представление версии.
    std::string to_string() const { return raw_; }

    bool operator==(const PythonVersion& other) const noexcept {
        return version_ == other.version_ && raw_ == other.raw_;
    }
    auto operator<=>(const PythonVersion& other) const { return version_ <=> other.version_; }

private:
    std::string raw_;
    yv::Version version_;
};

/// Имя переменной окружения ограничения сборки для реализации.
std::string_view python_build_version_variable(ImplementationName implementation);

/// Прочитать версию сборки для реализации из переменной окружения.
std::variant<std::optional<std::string>, BuildVersionError> python_build_version_from_env(
    ImplementationName implementation);

/// Прочитать версии сборок для всех реализаций из переменных окружения.
std::variant<std::map<ImplementationName, std::string>, BuildVersionError>
python_build_versions_from_env();

} // namespace yv::python

namespace std {

template <>
struct hash<yv::python::PythonVersion> {
    std::size_t operator()(const yv::python::PythonVersion& v) const noexcept {
        return std::hash<std::string>{}(v.raw());
    }
};

} // namespace std
