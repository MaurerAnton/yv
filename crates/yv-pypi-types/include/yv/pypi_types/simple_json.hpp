#pragma once

// yv-pypi-types: PEP 691 JSON Simple API и PEP 792 ProjectStatus
// Порт uv-pypi-types::simple_json и uv-pypi-types::project_status
// Пространство имён: yv::pypi

#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pypi_types/hash.hpp"
#include "yv/small_string.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

namespace yv::pypi {

// ============================================================================
// ProjectStatus (PEP 792)
// ============================================================================

namespace project_status {

/// Маркер статуса проекта PEP 792.
enum class Status : uint8_t {
    Active,
    Archived,
    Quarantined,
    Deprecated,
};

/// Разобрать строку статуса проекта (регистрозависимо; неизвестные -> nullopt).
std::optional<Status> status_from_str(std::string_view s);

/// Каноническое строковое имя статуса (`active`, `archived`, `quarantined`, `deprecated`).
std::string_view to_string(Status s);

/// Структура `project-status` из PEP 691 / PEP 792.
struct ProjectStatus {
    Status status{Status::Active};
    std::optional<SmallString> reason;

    static ProjectStatus from_json(const nlohmann::json& j);
    nlohmann::json to_json() const;

    bool is_active() const noexcept { return status == Status::Active; }
    bool is_archived() const noexcept { return status == Status::Archived; }
    bool is_quarantined() const noexcept { return status == Status::Quarantined; }
    bool is_deprecated() const noexcept { return status == Status::Deprecated; }

    bool operator==(const ProjectStatus&) const = default;
};

} // namespace project_status

using project_status::ProjectStatus;
using ProjectStatusEnum = project_status::Status;

// ============================================================================
// CoreMetadataField (bool | Hashes)
// ============================================================================

/// Значение поля `core-metadata` / `data-dist-info-metadata` в файле Simple API.
struct CoreMetadataField {
    enum class Kind : uint8_t { Bool, Hashes };

    Kind kind{Kind::Bool};
    bool is_available{false};
    Hashes hashes;

    static CoreMetadataField from_bool(bool v) {
        CoreMetadataField f;
        f.kind = Kind::Bool;
        f.is_available = v;
        return f;
    }

    static CoreMetadataField from_hashes(Hashes h) {
        CoreMetadataField f;
        f.kind = Kind::Hashes;
        f.hashes = std::move(h);
        return f;
    }

    /// Доступны ли метаданные (true, если bool==true или задан хеш).
    bool available() const noexcept {
        return kind == Kind::Bool ? is_available : !hashes.is_empty();
    }

    static CoreMetadataField from_json(const nlohmann::json& j);
    nlohmann::json to_json() const;

    bool operator==(const CoreMetadataField&) const = default;
};

// ============================================================================
// Yanked (bool | Reason)
// ============================================================================

/// Информация о yanked-файле: либо булево значение, либо строка-причина.
struct Yanked {
    enum class Kind : uint8_t { Bool, Reason };

    Kind kind{Kind::Bool};
    bool value{false};
    SmallString reason;

    static Yanked from_bool(bool v) {
        Yanked y;
        y.kind = Kind::Bool;
        y.value = v;
        return y;
    }

    static Yanked from_reason(SmallString r) {
        Yanked y;
        y.kind = Kind::Reason;
        y.reason = std::move(r);
        return y;
    }

    bool is_yanked() const noexcept {
        return kind == Kind::Bool ? value : true;
    }

    static Yanked from_json(const nlohmann::json& j);
    nlohmann::json to_json() const;

    bool operator==(const Yanked&) const = default;
};

// ============================================================================
// SimpleMetadatum (файл в PEP 691 Simple API)
// ============================================================================

/// Описание одного файла дистрибутива в ответе PEP 691.
struct SimpleMetadatum {
    std::optional<CoreMetadataField> core_metadata;
    std::optional<std::string> dist_info_metadata;
    std::string filename;
    Hashes hashes;
    std::optional<VersionSpecifiers> requires_python;
    std::optional<std::string> requires_python_raw;
    std::optional<uint64_t> size;
    std::optional<std::string> upload_time;
    std::optional<std::chrono::system_clock::time_point> upload_time_tp;
    std::string url;
    std::optional<Yanked> yanked;

    bool is_yanked() const noexcept { return yanked && yanked->is_yanked(); }

    static SimpleMetadatum from_json(const nlohmann::json& j);
    nlohmann::json to_json() const;

    bool operator==(const SimpleMetadatum&) const = default;
};

// ============================================================================
// SimpleJson (PEP 691 ответ)
// ============================================================================

/// Ответ PEP 691 Simple API JSON (`vnd.pypi.simple.v1`).
struct SimpleJson {
    std::string meta_version;
    project_status::ProjectStatus project_status;
    std::vector<std::string> versions;
    std::vector<SimpleMetadatum> files;
    std::vector<std::pair<std::string, std::string>> project_urls;

    /// Разобрать JSON-ответ PEP 691.
    static SimpleJson parse(std::string_view json_str);
    static SimpleJson from_json(const nlohmann::json& j);

    /// Сериализовать в JSON-объект PEP 691.
    nlohmann::json to_json() const;
    std::string to_string() const;

    bool operator==(const SimpleJson&) const = default;
};

// ============================================================================
// SimpleDetailMetadata (PEP 714 / детальная выдача)
// ============================================================================

/// Детальные метаданные проекта из PEP 691 `project_status` и `files`.
struct SimpleDetailMetadata {
    project_status::ProjectStatus project_status;
    std::vector<SimpleMetadatum> files;

    static SimpleDetailMetadata from_json(const nlohmann::json& j);
    nlohmann::json to_json() const;

    bool operator==(const SimpleDetailMetadata&) const = default;
};

} // namespace yv::pypi
