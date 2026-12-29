#pragma once

// yv-publish: опции публикации, типы дистрибутивов и сводка публикации
// (порт uv-publish 0.14.0). Пространство имён: yv::publish

#include "yv/pypi_types/hash.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace yv::publish {

/// URL загрузки PyPI Warehouse по умолчанию.
inline constexpr std::string_view DEFAULT_PUBLISH_URL = "https://upload.pypi.org/legacy/";

/// Режим доверенной публикации (паритет с uv-configuration::TrustedPublishing).
enum class TrustedPublishing {
    Automatic,
    Always,
    Never,
};

/// Режим генерации PEP 740 attestations (паритет с uv-configuration::Attestations).
enum class AttestationsMode {
    Automatic,
    Always,
    Never,
};

/// Тип загружаемого дистрибутива.
enum class DistributionKind {
    Wheel,
    SourceDist,
};

/// Параметры операции публикации.
struct PublishOptions {
    std::string publish_url = std::string(DEFAULT_PUBLISH_URL);
    std::optional<std::string> check_url;
    std::optional<std::string> username;
    std::optional<std::string> password;
    std::optional<std::string> token;
    TrustedPublishing trusted_publishing = TrustedPublishing::Automatic;
    bool dry_run = false;
    bool no_attestations = false;
    bool skip_existing = false;
    std::string keyring_provider = "disabled";
    std::vector<std::string> insecure_hosts;
    bool skip_signing = false;
};

/// Классификация статуса HTTP-ответа сервера публикации.
enum class UploadStatus {
    Uploaded,
    AlreadyExists,
    Failed,
};

/// Ошибка операции публикации (паритет с uv-publish::PublishError / PublishSendError).
class PublishError : public std::runtime_error {
public:
    enum class Kind {
        InvalidFilename,
        PrepareFailed,
        SendFailed,
        HashMismatch,
        MissingHash,
        TrustedPublishingFailed,
        AttestationError,
        HttpError,
        AuthError,
        IoError,
    };

    PublishError(Kind kind, const std::string& message)
        : std::runtime_error(message), kind_(kind) {}

    Kind kind() const noexcept { return kind_; }

private:
    Kind kind_;
};

/// Подготовленный дистрибутив и вычисленные хеши.
struct DistributionFile {
    std::filesystem::path path;
    std::string raw_filename;
    DistributionKind kind = DistributionKind::Wheel;
    std::string package_name;
    std::string package_version;
    std::uint64_t size = 0;

    yv::pypi::HashDigest md5;
    yv::pypi::HashDigest sha256;
    yv::pypi::HashDigest blake2b;

    /// Загрузить файл, разобрать имя, извлечь CoreMetadata и вычислить MD5/SHA256/BLAKE2b.
    static DistributionFile from_path(const std::filesystem::path& path);
};

/// Итог загрузки одного файла.
struct UploadResult {
    std::string filename;
    UploadStatus status = UploadStatus::Failed;
    int http_status = 0;
    std::string message;
    bool skipped = false;
};

/// Сводка выполнения `publish_files`.
struct PublishSummary {
    std::vector<std::string> uploaded;
    std::vector<std::string> skipped;
    std::vector<std::string> failed;
    bool dry_run = false;
    std::vector<UploadResult> results;

    bool ok() const noexcept { return failed.empty(); }
    std::size_t total() const noexcept {
        return uploaded.size() + skipped.size() + failed.size();
    }
};

} // namespace yv::publish
