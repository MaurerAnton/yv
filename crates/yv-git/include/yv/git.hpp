#pragma once

#include <atomic>

#include "yv/auth.hpp"
#include "yv/cache_key.hpp"
#include "yv/fs.hpp"
#include "yv/git_types.hpp"
#include "yv/redacted.hpp"
#include "yv/static.hpp"
#include "yv/unix.hpp"
#include "yv/warnings.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace yv::git {

namespace fs = std::filesystem;

// ============================================================
// GitError (паритет с uv_git::GitError)
// ============================================================

enum class GitErrorKind {
    GitNotFound,
    GitLfsNotFound,
    GitLfsNotConfigured,
    Other,
    TransportNotAllowed,
    CommandFailed,
    InvalidOid,
    CheckoutMismatch,
};

/// Ошибка выполнения Git-операции с поддержкой контекста и редактирования секретов.
class GitError : public std::runtime_error {
public:
    GitError(GitErrorKind kind, std::string message)
        : std::runtime_error(message), kind_(kind), detail_(std::move(message)) {}

    GitError(GitErrorKind kind,
             std::string message,
             std::optional<int> exit_code,
             std::string stdout_text,
             std::string stderr_text)
        : std::runtime_error(message),
          kind_(kind),
          detail_(message),
          exit_code_(exit_code),
          stdout_text_(std::move(stdout_text)),
          stderr_text_(std::move(stderr_text)) {}

    GitErrorKind kind() const noexcept { return kind_; }
    const std::string& detail() const noexcept { return detail_; }
    std::optional<int> exit_code() const noexcept { return exit_code_; }
    const std::string& stdout_text() const noexcept { return stdout_text_; }
    const std::string& stderr_text() const noexcept { return stderr_text_; }

    /// Вернуть новую ошибку с добавленным контекстом (аналог anyhow::Context).
    GitError with_context(std::string context) const {
        GitError out = *this;
        out.contexts_.push_back(std::move(context));
        out.message_ = context;
        return out;
    }

    const std::vector<std::string>& contexts() const noexcept { return contexts_; }

private:
    GitErrorKind kind_{GitErrorKind::Other};
    std::string message_;
    std::string detail_;
    std::optional<int> exit_code_;
    std::string stdout_text_;
    std::string stderr_text_;
    std::vector<std::string> contexts_;
};

// ============================================================
// Настройки HTTP/транспорта (паритет с GitHttpSettings)
// ============================================================

struct GitHttpSettings {
    bool disable_ssl{false};
    bool offline{false};

    GitHttpSettings& with_disabled_ssl(bool v) {
        disable_ssl = v;
        return *this;
    }

    GitHttpSettings& with_offline(bool v) {
        offline = v;
        return *this;
    }
};

/// Инициализирована ли расшифровка Git LFS (UTF-8 строка ошибки, если git lfs не найден).
extern const char* const GIT_LFS_DISABLED_BY_ENV;

// ============================================================
// Поиск исполняемого файла git и безопасный запуск подпроцессов
// ============================================================

/// Найти исполняемый файл `git` в PATH.
std::optional<fs::path> find_git_executable();

/// Обновить настройки окружения для дочернего процесса git:
/// убирает унаследованные GIT_DIR/GIT_WORK_TREE и т.п., выставляет GIT_TERMINAL_PROMPT=0.
void configure_git_env(yv::unix_util::SubprocessOptions& opts,
                       const GitHttpSettings& settings = {});

/// Проверить доступность git-lfs (аналог GIT_LFS).
bool is_git_lfs_available();

/// Проверить наличие `git lfs` с учётом UV_INTERNAL__TEST_LFS_DISABLED.
std::optional<std::string> git_lfs_unavailable_reason();

// ============================================================
// GitCredentials / GitStore (паритет с uv-git/src/credentials.rs)
// ============================================================

/// Глобальное хранилище учётных данных Git для текущего процесса.
class GitCredentials {
public:
    /// Сохранить учётные данные для канонического URL репозитория.
    static void store_credentials(const yv::cache_key::GitUpstreamUrl& url,
                                  yv::auth::Credentials credentials);

    /// Сохранить учётные данные для DisplaySafeUrl.
    static void store_credentials(const DisplaySafeUrl& url,
                                  yv::auth::Credentials credentials);

    /// Получить учётные данные для URL репозитория.
    static std::optional<yv::auth::Credentials> get_credentials(
        const yv::cache_key::GitUpstreamUrl& url);

    /// Получить учётные данные для DisplaySafeUrl.
    static std::optional<yv::auth::Credentials> get_credentials(const DisplaySafeUrl& url);

    /// Извлечь учётные данные из URL и сохранить их. Возвращает true, если хранилище обновлено.
    /// Может бросить yv::auth::CredentialsFromUrlError.
    static bool store_credentials_from_url(const DisplaySafeUrl& url);

    /// Строковый вариант store_credentials_from_url.
    static bool store_credentials_from_url(std::string_view url);

    /// Применить сохранённые учётные данные к URL (возвращает новый URL).
    static DisplaySafeUrl apply_to_url(const DisplaySafeUrl& url);

    /// Очистить глобальное хранилище (для тестов).
    static void clear();
};

// ============================================================
// GitRateLimit (паритет с uv-git/src/rate_limit.rs)
// ============================================================

/// Глобальный трекер состояния GitHub REST API rate limit.
class GitRateLimit {
public:
    void activate() noexcept { active_.store(true, std::memory_order_relaxed); }
    bool is_active() const noexcept { return active_.load(std::memory_order_relaxed); }
    void reset() noexcept { active_.store(false, std::memory_order_relaxed); }

    /// Определить, применил ли GitHub ограничение скорости (HTTP 403 или 429).
    static bool is_github_rate_limited(int status_code) noexcept {
        return status_code == 403 || status_code == 429;
    }

private:
    mutable std::atomic<bool> active_{false};
};

/// Глобальный статус rate-limit GitHub.
GitRateLimit& github_rate_limit_status();

// ============================================================
// GitRepository / GitRemote / GitDatabase / GitCheckout
// ============================================================

/// Локальный Git-репозиторий на файловой системе.
class GitRepository {
public:
    /// Открыть существующий репозиторий в `path` (`git --git-dir=.git rev-parse`).
    static GitRepository open(const fs::path& path, GitHttpSettings settings = {});

    /// Попытаться открыть репозиторий, не бросая исключения.
    static std::optional<GitRepository> try_open(const fs::path& path,
                                                 GitHttpSettings settings = {});

    /// Инициализировать новый репозиторий в `path` (`git init`).
    static GitRepository init(const fs::path& path, GitHttpSettings settings = {});

    /// Разрешить ссылку на коммит в OID.
    GitOid resolve(const GitReference& reference) const;

    /// Выполнить `git rev-parse <refname>` в этом репозитории.
    std::optional<GitOid> rev_parse(std::string_view refname) const;

    /// Проверить LFS-объекты для refname (`git lfs fsck --objects <refname>`).
    bool lfs_fsck_objects(std::string_view refname) const;

    const fs::path& path() const noexcept { return path_; }
    GitHttpSettings settings() const noexcept { return settings_; }

    /// Изменить настройки транспорта.
    GitRepository& with_settings(GitHttpSettings s) {
        settings_ = s;
        return *this;
    }

    bool operator==(const GitRepository& o) const {
        return path_ == o.path_ && settings_.disable_ssl == o.settings_.disable_ssl &&
               settings_.offline == o.settings_.offline;
    }

private:
    GitRepository(fs::path path, GitHttpSettings settings)
        : path_(std::move(path)), settings_(settings) {}

    fs::path path_;
    GitHttpSettings settings_;
};

/// Локальная база данных (клон) удалённого Git-репозитория.
class GitDatabase;
class GitCheckout;

/// Удалённый Git-репозиторий.
class GitRemote {
public:
    explicit GitRemote(DisplaySafeUrl url) : url_(std::move(url)) {}

    const DisplaySafeUrl& url() const noexcept { return url_; }

    /// Открыть существующую базу данных по пути `db_path`.
    GitDatabase db_at(const fs::path& db_path, GitHttpSettings settings = {}) const;

    /// Попытаться открыть базу данных, вернуть nullopt при ошибке.
    std::optional<GitDatabase> try_db_at(const fs::path& db_path,
                                         GitHttpSettings settings = {}) const;

    /// Синхронизировать `into` с удалённым репозиторием и разрешить ревизию.
    std::pair<GitDatabase, GitOid> checkout(const fs::path& into,
                                            std::optional<GitDatabase> db,
                                            const GitReference& reference,
                                            std::optional<GitOid> locked_rev,
                                            GitHttpSettings settings,
                                            bool with_lfs) const;

    bool operator==(const GitRemote& o) const { return url_.as_str() == o.url_.as_str(); }

private:
    DisplaySafeUrl url_;
};

/// Локальная база данных Git для множественного клонирования checkout'ов.
class GitDatabase {
public:
    /// Выполнить checkout ревизии `rev` в каталог `destination` (с переиспользованием свежего checkout).
    GitCheckout copy_to(const GitOid& rev, const fs::path& destination) const;

    /// Получить сокращённый OID ревизии (`git rev-parse --short <rev>`).
    std::string to_short_id(const GitOid& revision) const;

    /// Содержит ли база данных коммит с указанным OID.
    bool contains(const GitOid& oid) const;

    /// Содержит ли база данных необходимые LFS-артефакты для коммита.
    bool contains_lfs_artifacts(const GitOid& oid) const;

    /// Задать/сбросить состояние LFS.
    GitDatabase with_lfs_ready(std::optional<bool> lfs) const {
        GitDatabase copy = *this;
        copy.lfs_ready_ = lfs;
        return copy;
    }

    const GitRepository& repo() const noexcept { return repo_; }
    const GitRemote& remote() const noexcept { return remote_; }
    std::optional<bool> lfs_ready() const noexcept { return lfs_ready_; }

private:
    friend class GitRemote;
    GitDatabase(GitRemote remote, GitRepository repo, std::optional<bool> lfs_ready)
        : remote_(std::move(remote)),
          repo_(std::move(repo)),
          lfs_ready_(lfs_ready) {}

    GitRemote remote_;
    GitRepository repo_;
    std::optional<bool> lfs_ready_;
};

/// Локальный checkout конкретной ревизии Git.
class GitCheckout {
public:
    /// Клонировать репозиторий из `database` в `into` для ревизии `revision`.
    static GitCheckout clone_into(const fs::path& into,
                                  const GitDatabase& database,
                                  const GitOid& revision,
                                  const DisplaySafeUrl& original_remote_url);

    /// Проверить, указывает ли HEAD checkout'а на ожидаемую ревизию и существует ли маркер `.ok`.
    bool is_fresh() const;

    /// Проиндексировано ли состояние LFS.
    std::optional<bool> lfs_ready() const noexcept { return lfs_ready_; }

    /// Вернуть копию с обновлённым состоянием LFS.
    GitCheckout with_lfs_ready(std::optional<bool> lfs) const {
        GitCheckout copy = *this;
        copy.lfs_ready_ = lfs;
        return copy;
    }

    const fs::path& path() const noexcept { return repo_.path(); }
    const GitOid& revision() const noexcept { return revision_; }
    const GitRepository& repo() const noexcept { return repo_; }

private:
    friend class GitDatabase;
    GitCheckout(GitOid revision, GitRepository repo)
        : revision_(std::move(revision)), repo_(std::move(repo)) {}

    std::optional<bool> reset(std::optional<bool> with_lfs,
                              const DisplaySafeUrl& original_remote_url) const;

    GitOid revision_;
    GitRepository repo_;
    std::optional<bool> lfs_ready_;
};

// ============================================================
// Вспомогательные функции Git (паритет с uv-git/src/git.rs)
// ============================================================

/// Расширение маркера успешного завершения checkout'а.
inline constexpr const char* CHECKOUT_READY_EXTENSION = "ok";

/// Конфиг `-c` для инициализации прямых подмодулей без утечки учётных данных в конфигурацию.
std::vector<std::string> submodule_update_config(const DisplaySafeUrl& original_remote_url);

/// Конфиг `-c` для аутентификации подмодулей без изменения базового URL.
std::vector<std::string> submodule_auth_config(const DisplaySafeUrl& original_remote_url);

/// Схема + authority + корневой путь "/" (для `url.*.insteadOf`).
DisplaySafeUrl remote_url_root(DisplaySafeUrl url);

/// Отредактировать учётные данные URL в тексте ошибки Git.
std::string redact_git_error_message(std::string_view message, const DisplaySafeUrl& url);

/// Выполнить fetch указанной ссылки в локальный репозиторий.
void fetch_repository(const GitRepository& repo,
                      const DisplaySafeUrl& remote_url,
                      const GitReference& reference);

/// Загрузить Git LFS объекты для ревизии.
bool fetch_lfs(const GitRepository& repo,
               const DisplaySafeUrl& url,
               const GitOid& revision);

// ============================================================
// Reporter / Fetch / GitSource (паритет с uv-git/src/source.rs)
// ============================================================

/// Интерфейс репортёра прогресса checkout'ов Git.
class Reporter {
public:
    virtual ~Reporter() = default;

    /// Вызывается при начале checkout'а; возвращает идентификатор задачи.
    virtual std::size_t on_checkout_start(const DisplaySafeUrl& url, std::string_view rev) = 0;

    /// Вызывается при завершении checkout'а.
    virtual void on_checkout_complete(const DisplaySafeUrl& url,
                                      std::string_view rev,
                                      std::size_t index) = 0;
};

/// Результат загрузки Git-источника.
class Fetch {
public:
    Fetch(GitUrl git, fs::path path, bool lfs_ready)
        : git_(std::move(git)), path_(std::move(path)), lfs_ready_(lfs_ready) {}

    const GitUrl& git() const noexcept { return git_; }
    const fs::path& path() const noexcept { return path_; }
    bool lfs_ready() const noexcept { return lfs_ready_; }

    /// Проверить, что checkout содержит запрошенные артефакты Git LFS.
    void check_lfs() const;

private:
    GitUrl git_;
    fs::path path_;
    bool lfs_ready_;
};

/// Удалённый Git-источник, который можно получить локально в кеше.
class GitSource {
public:
    GitSource(GitUrl git, fs::path cache, GitHttpSettings settings = {})
        : git_(std::move(git)), settings_(settings), cache_(std::move(cache)) {}

    /// Назначить репортёр.
    GitSource& with_reporter(std::shared_ptr<Reporter> reporter) {
        reporter_ = std::move(reporter);
        return *this;
    }

    /// Скачать/обновить репозиторий и подготовить checkout.
    Fetch fetch() const;

private:
    GitUrl git_;
    GitHttpSettings settings_;
    fs::path cache_;
    std::shared_ptr<Reporter> reporter_;
};

// ============================================================
// RepositoryReference / GitResolver (паритет с uv-git/src/resolver.rs)
// ============================================================

/// Абстрактная ссылка на Git-репозиторий (канонический URL + ссылка).
struct RepositoryReference {
    yv::cache_key::GitUpstreamUrl url;
    GitReference reference;

    RepositoryReference(yv::cache_key::GitUpstreamUrl u, GitReference r)
        : url(std::move(u)), reference(std::move(r)) {}

    static RepositoryReference from_git_url(const GitUrl& git) {
        return RepositoryReference(yv::cache_key::GitUpstreamUrl(git.url()), git.git_reference());
    }

    bool operator==(const RepositoryReference& o) const {
        return url == o.url && reference == o.reference;
    }
    bool operator!=(const RepositoryReference& o) const { return !(*this == o); }
};

/// Разрешённая ссылка с точным SHA коммита.
struct ResolvedRepositoryReference {
    RepositoryReference reference;
    GitOid sha;

    bool operator==(const ResolvedRepositoryReference& o) const {
        return reference == o.reference && sha == o.sha;
    }
};

enum class GitResolverErrorKind {
    Io,
    LockedFile,
    Git,
    Http,
};

/// Ошибка GitResolver (с методом is_user_failure()).
class GitResolverError : public std::runtime_error {
public:
    GitResolverError(GitResolverErrorKind kind,
                     std::string message,
                     std::optional<int> http_status = std::nullopt,
                     bool is_io_error = false)
        : std::runtime_error(message),
          kind_(kind),
          http_status_(http_status),
          is_io_error_(is_io_error) {}

    GitResolverErrorKind kind() const noexcept { return kind_; }
    std::optional<int> http_status() const noexcept { return http_status_; }

    /// Вернуть true, если это ожидаемая пользовательская ошибка (аналог upstream).
    bool is_user_failure() const noexcept {
        switch (kind_) {
            case GitResolverErrorKind::Git:
                if (http_status_.has_value()) return *http_status_ == 404;
                return !is_io_error_;
            case GitResolverErrorKind::Http:
                return http_status_.has_value() && *http_status_ == 404;
            case GitResolverErrorKind::Io:
            case GitResolverErrorKind::LockedFile:
                return false;
        }
        return false;
    }

private:
    GitResolverErrorKind kind_;
    std::optional<int> http_status_;
    bool is_io_error_{false};
};

/// Потокобезопасный дедуплицирующий резолвер Git-репозиториев.
class GitResolver {
public:
    GitResolver();

    /// Вставить соответствие ссылки и точного OID.
    void insert(const RepositoryReference& reference, GitOid sha) const;

    /// Получить точный OID для ссылки, если известен.
    std::optional<GitOid> get(const RepositoryReference& reference) const;

    /// Получить точный OID для GitUrl, если известен.
    std::optional<GitOid> get_precise(const GitUrl& url) const;

    /// Попытаться разрешить коммит через GitHub REST API без вызова git.
    /// При ошибке сети возвращает nullopt (в upstream — Ok(None) или ошибка reqwest).
    /// Бросает GitResolverError при ошибке парсинга SHA или несовпадении точного коммита.
    std::optional<GitOid> github_fast_path(const GitUrl& url) const;

    /// Перегрузка с пользовательской функцией HTTP GET (для оффлайн-тестирования).
    /// fetcher возвращает пару (status_code, body).
    std::optional<GitOid> github_fast_path(
        const GitUrl& url,
        const std::function<std::pair<int, std::string>(const std::string&,
                                                         const std::vector<std::pair<std::string, std::string>>&)>&
            fetcher) const;

    /// Скачать репозиторий в кеш с межпроцессной блокировкой и внутрипроцессной дедупликацией.
    Fetch fetch(const GitUrl& url,
                GitHttpSettings http_settings,
                const fs::path& cache,
                std::shared_ptr<Reporter> reporter = nullptr) const;

    /// Вернуть URL с точным коммитом, если он уже известен резолверу.
    std::optional<GitUrl> precise(const GitUrl& url) const;

    /// Проверить, ссылаются ли два Git URL на один и тот же точный коммит.
    bool same_ref(const GitUrl& a, const GitUrl& b) const;

private:
    struct SharedState {
        mutable std::mutex map_mutex;
        std::unordered_map<std::string, GitOid> resolved;

        mutable std::mutex lock_mutex;
        std::unordered_map<std::string, std::shared_ptr<std::mutex>> lock_mutexes;
    };

    static std::string reference_key(const RepositoryReference& ref);
    std::shared_ptr<std::mutex> mutex_for_lock_path(const std::string& lock_path) const;

    std::shared_ptr<SharedState> state_;
};

// ============================================================
// Обратная совместимость со старым API yv::git
// ============================================================

/// Клонировать репозиторий по URL в `dest` (через безопасный run_subprocess).
bool clone(const GitUrl& url, const std::filesystem::path& dest);

/// Выполнить `git fetch` в каталоге `repo` (через безопасный run_subprocess).
bool fetch(const std::filesystem::path& repo);

/// Получить текущий HEAD SHA репозитория в каталоге `repo` (через безопасный run_subprocess).
std::optional<std::string> current_revision(const std::filesystem::path& repo);

} // namespace yv::git

// Хеш RepositoryReference для использования в unordered_map.
template <>
struct std::hash<yv::git::RepositoryReference> {
    std::size_t operator()(const yv::git::RepositoryReference& ref) const noexcept {
        std::size_t h1 = std::hash<yv::cache_key::GitUpstreamUrl>{}(ref.url);
        std::size_t h2 = std::hash<yv::git::GitReference>{}(ref.reference);
        return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
    }
};
