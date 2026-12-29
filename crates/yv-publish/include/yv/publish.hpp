#pragma once

// yv-publish: клиент Warehouse Upload API, multipart/form-data, check-url и OIDC
// (порт uv-publish/src/lib.rs и trusted_publishing.rs). Пространство имён: yv::publish

#include "yv/publish/types.hpp"
#include "yv/sigstore.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::publish {

/// Полученный короткоживущий токен доверенной публикации PyPI.
struct TrustedPublishingToken {
    std::string value;
    bool empty() const noexcept { return value.empty(); }
    std::string to_string() const { return value; }
    bool operator==(const TrustedPublishingToken&) const = default;
};

/// Результат проверки существования файла в индексе `check_url`.
enum class CheckExistingStatus {
    NotFound,
    IdenticalExists,
    HashMismatch,
    MissingRemoteHash,
};

/// Результат `check_file_exists`.
struct CheckExistingResult {
    CheckExistingStatus status = CheckExistingStatus::NotFound;
    yv::pypi::HashAlgorithm remote_algorithm = yv::pypi::HashAlgorithm::Sha256;
    std::string remote_hash;
    std::string local_hash;
    std::string message;
};

/// Низкоуровневый HTTP-ответ libcurl (используется во всех сетевых операциях).
struct HttpResponse {
    int status_code = 0;
    std::map<std::string, std::string> headers; // имена в нижнем регистре
    std::string body;
    std::string error;

    bool ok() const noexcept { return error.empty(); }
    bool is_success() const noexcept { return status_code >= 200 && status_code < 300; }
    std::optional<std::string> header(std::string_view name) const;
};

/// Выполнить HTTP-запрос через libcurl (без вызова внешней оболочки).
HttpResponse http_request(std::string_view method,
                          std::string_view url,
                          const std::map<std::string, std::string>& headers,
                          std::string_view request_body,
                          const std::vector<std::string>& insecure_hosts = {},
                          long timeout_secs = 60);

/// Проверить в PEP 503/691 Simple API, существует ли файл и совпадают ли хеши.
CheckExistingResult check_file_exists(const DistributionFile& file, std::string_view check_url);

/// Получить ambient OIDC-токен из CI-окружения (GitHub Actions / GitLab CI).
std::optional<std::string> get_ambient_oidc_token(std::string_view audience);

/// Обменять OIDC-токен на короткоживущий токен публикации PyPI через `/_/oidc/mint-token`.
TrustedPublishingToken obtain_oidc_token(std::string_view publish_url);

/// Отозвать полученный токен доверенной публикации через `/_/oidc/burn-token`.
bool burn_trusted_publishing_token(std::string_view publish_url,
                                   const TrustedPublishingToken& token);

/// Сгенерировать PEP 740 attestation для файла через `yv::sigstore`.
std::optional<yv::sigstore::Attestation> generate_publish_attestation(
    const DistributionFile& file,
    std::string_view oidc_token);

/// Собрать поля формы `multipart/form-data` для публикации (Core Metadata 2.3/2.4).
std::vector<std::pair<std::string, std::string>> build_upload_form_fields(
    const DistributionFile& file,
    const std::optional<std::string>& attestations_json = std::nullopt);

/// Собрать бинарное тело `multipart/form-data` с указанной границей `boundary`.
std::string build_multipart_body(
    const std::string& boundary,
    const std::vector<std::pair<std::string, std::string>>& fields,
    const std::filesystem::path& content_path,
    const std::string& content_filename);

/// Разобрать ошибки Warehouse (JSON `message`/`code`, `detail`, plain text, HTML).
std::string extract_error_message(std::string_view body, int status_code);

/// Загрузить один подготовленный дистрибутив на Warehouse.
UploadResult upload_file(const DistributionFile& file, const PublishOptions& options);

/// Опубликовать набор файлов (с поддержкой `dry_run`, `check_url`, `skip_existing`).
PublishSummary publish_files(const std::vector<std::filesystem::path>& paths,
                             const PublishOptions& options);

} // namespace yv::publish
