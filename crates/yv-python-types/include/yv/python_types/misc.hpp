#pragma once

// yv-python-types: вспомогательные типы (PythonArchitecture, PythonDownloadMirrors, Prefix, Target)
// Паритет с upstream uv-python-types/src/{architecture,mirrors,prefix,target}.rs
// Пространство имён: yv::python

#include "yv/platform.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace yv::python {

/// Архитектура, используемая если запрос Python не указывает её явно.
struct PythonArchitecture {
    platform::Arch arch;

    PythonArchitecture() = default;
    explicit PythonArchitecture(platform::Arch a) : arch(std::move(a)) {}

    static std::variant<PythonArchitecture, platform::Error> parse(std::string_view s);

    platform::Arch into_inner() const noexcept { return arch; }
    std::string to_string() const { return arch.to_string(); }

    bool operator==(const PythonArchitecture& other) const { return arch == other.arch; }
};

/// Пользовательские зеркала для загрузки управляемого Python.
struct PythonDownloadMirrors {
    /// Зеркало для CPython (python-build-standalone).
    std::optional<std::string> cpython;
    /// Зеркало для PyPy.
    std::optional<std::string> pypy;
    /// Зеркало для GraalPy.
    std::optional<std::string> graalpy;
    /// Зеркало для Pyodide.
    std::optional<std::string> pyodide;

    bool operator==(const PythonDownloadMirrors&) const = default;
};

/// Каталог `--prefix` для установки пакетов отдельно от окружения.
struct Prefix {
    std::filesystem::path path;

    Prefix() = default;
    explicit Prefix(std::filesystem::path p) : path(std::move(p)) {}

    const std::filesystem::path& root() const noexcept { return path; }

    bool operator==(const Prefix& other) const { return path == other.path; }
};

/// Каталог `--target` для установки пакетов отдельно от окружения.
struct Target {
    std::filesystem::path path;

    Target() = default;
    explicit Target(std::filesystem::path p) : path(std::move(p)) {}

    const std::filesystem::path& root() const noexcept { return path; }

    bool operator==(const Target& other) const { return path == other.path; }
};

} // namespace yv::python
