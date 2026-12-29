#pragma once

// yv-python-types: PythonRequest (флаг `--python`)
// Пространство имён: yv::python

#include "yv/python_types/version_request.hpp"
#include "yv/python_types/download_request.hpp"

namespace yv::python {

// ============================================================================
// PythonRequest
// ============================================================================

/// Запрос на поиск установки Python (флаг `--python`).
class PythonRequest {
public:
    enum class Kind : uint8_t {
        Default = 0,
        Any = 1,
        Version = 2,
        Directory = 3,
        File = 4,
        ExecutableName = 5,
        Implementation = 6,
        ImplementationVersion = 7,
        Key = 8,
    };

    /// Конструктор по умолчанию -> PythonRequest::Default.
    PythonRequest() : kind_(Kind::Default) {}

    static PythonRequest make_default() { return PythonRequest(); }
    static PythonRequest make_any();
    static PythonRequest make_version(VersionRequest version);
    static PythonRequest make_directory(std::filesystem::path path);
    static PythonRequest make_file(std::filesystem::path path);
    static PythonRequest make_executable_name(std::string name);
    static PythonRequest make_implementation(ImplementationName impl);
    static PythonRequest make_implementation_version(ImplementationName impl,
                                                     VersionRequest version);
    static PythonRequest make_key(PythonDownloadRequest key);

    /// Создать запрос из VersionSpecifiers (std::nullopt, если пусто).
    static std::optional<PythonRequest> from_specifiers(const yv::VersionSpecifiers& specifiers);

    /// Разобрать значение флага `--python` (никогда не завершается ошибкой).
    static PythonRequest parse(std::string_view value);

    /// Разобрать запрос с разрешением относительных путей от рабочей директории.
    static PythonRequest parse_with_working_directory(std::string_view value,
                                                      const std::filesystem::path& working_directory);

    /// Попытаться разобрать имя инструмента (`uvx python311`).
    static std::variant<std::optional<PythonRequest>, PythonRequestError> try_from_tool_name(
        std::string_view value);

    Kind kind() const noexcept { return kind_; }

    // Специализированные аксессоры (предусловие: соответствующий kind).
    const VersionRequest& version_request() const { return std::get<VersionRequest>(data_); }
    const std::filesystem::path& path() const { return std::get<std::filesystem::path>(data_); }
    const std::string& executable_name_value() const { return std::get<std::string>(data_); }
    ImplementationName implementation() const { return std::get<ImplementationName>(data_); }
    const PythonDownloadRequest& key() const { return std::get<PythonDownloadRequest>(data_); }

    /// Для ImplementationVersion: вернуть пару (реализация, версия).
    const std::pair<ImplementationName, VersionRequest>& implementation_version() const {
        return std::get<std::pair<ImplementationName, VersionRequest>>(data_);
    }

    bool includes_patch() const;
    bool includes_prerelease() const;
    bool allows_prereleases() const;
    bool allows_debug() const;
    bool allows_alternative_implementations() const;
    bool is_explicit_system() const noexcept;

    /// Сериализация в каноническую строку (обратимую через parse).
    std::string to_canonical_string() const;

    /// Конвертация в конкретную версию PEP 440 при возможности.
    std::optional<yv::Version> as_pep440_version() const;

    /// Конвертация в VersionSpecifiers диапазона версий при возможности.
    std::optional<yv::VersionSpecifiers> as_version_specifiers() const;

    /// Проверка непустого пересечения с requires-python.
    bool intersects_specifiers(const yv::VersionSpecifiers& requires_python) const;

    /// Человекочитаемое Display-описание запроса.
    std::string to_string() const;

    /// Равенство по канонической строке (как в upstream).
    bool operator==(const PythonRequest& other) const {
        return to_canonical_string() == other.to_canonical_string();
    }
    bool operator!=(const PythonRequest& other) const { return !(*this == other); }

private:
    Kind kind_{Kind::Default};
    std::variant<std::monostate,
                 VersionRequest,
                 std::filesystem::path,
                 std::string,
                 ImplementationName,
                 std::pair<ImplementationName, VersionRequest>,
                 PythonDownloadRequest>
        data_;
};

} // namespace yv::python

namespace std {

template <>
struct hash<yv::python::PythonRequest> {
    std::size_t operator()(const yv::python::PythonRequest& req) const noexcept {
        return std::hash<std::string>{}(req.to_canonical_string());
    }
};

} // namespace std
