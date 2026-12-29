#include "yv/git.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace yv::git {

namespace {

using yv::unix_util::SubprocessOptions;
using yv::unix_util::SubprocessResult;
using yv::unix_util::run_subprocess;

// Расширение маркера завершённого checkout'а (дублирует константу из git.hpp для внутренних нужд).
constexpr const char* kCheckoutReadyExtension = "ok";

/// Удалить завершающие пробельные/перевод-строки символы (аналог str::trim_end).
std::string trim_end(std::string_view s) {
    std::size_t end = s.size();
    while (end > 0) {
        unsigned char c = static_cast<unsigned char>(s[end - 1]);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f') {
            --end;
        } else {
            break;
        }
    }
    return std::string(s.substr(0, end));
}

/// Найти путь к исполняемому файлу git или выбросить GitError::GitNotFound.
fs::path require_git() {
    auto path = find_git_executable();
    if (!path.has_value()) {
        throw GitError(GitErrorKind::GitNotFound,
                       "Git executable not found. Ensure that Git is installed and available.");
    }
    return *path;
}

/// Сформировать SubprocessOptions с очищенным окружением git и дополнительными параметрами.
SubprocessOptions make_git_options(const fs::path& cwd,
                                   const GitHttpSettings& settings,
                                   const std::vector<std::pair<std::string, std::string>>& extra_env = {},
                                   const std::vector<std::string>& extra_remove = {}) {
    SubprocessOptions opts;
    opts.cwd = cwd;
    configure_git_env(opts, settings);
    for (const auto& rm : extra_remove) {
        opts.env_remove.push_back(rm);
    }
    for (const auto& kv : extra_env) {
        opts.env_set.push_back(kv);
    }
    return opts;
}

namespace detail {
std::string format_exit_status(const SubprocessResult& res) {
    if (res.timed_out) return "timed out";
    if (res.signal != 0) return "signal: " + std::to_string(res.signal);
    return "exit status: " + std::to_string(res.exit_code);
}
} // namespace detail

/// Выполнить git и выбросить GitError при ошибке, включая stdout/stderr в сообщение.
SubprocessResult run_git_checked(const std::vector<std::string>& args,
                                 const SubprocessOptions& opts,
                                 const DisplaySafeUrl& remote_url) {
    fs::path git = require_git();
    std::vector<std::string> argv;
    argv.reserve(1 + args.size());
    argv.push_back(git.string());
    argv.insert(argv.end(), args.begin(), args.end());

    SubprocessResult res = run_subprocess(argv, opts);
    if (!res.ok()) {
        std::string desc = "process didn't exit successfully: `git";
        for (const auto& a : args) {
            desc += " '";
            desc += a;
            desc += "'";
        }
        desc += "` (" + detail::format_exit_status(res) + ")";
        if (res.exec_failed && !res.error_message.empty()) {
            desc += " (" + res.error_message + ")";
        }
        desc += "\n--- stdout\n" + res.stdout_str + "\n--- stderr\n" + res.stderr_str;
        desc = redact_git_error_message(desc, remote_url);
        throw GitError(GitErrorKind::CommandFailed, desc, res.exit_code, res.stdout_str, res.stderr_str);
    }
    return res;
}

} // namespace

const char* const GIT_LFS_DISABLED_BY_ENV = "Git LFS extension has been forcefully disabled.";

std::optional<fs::path> find_git_executable() {
    return yv::fs_util::which("git");
}

void configure_git_env(SubprocessOptions& opts, const GitHttpSettings& settings) {
    // Убираем переменные, которые ломают выбор репозитория при запуске git изнутри git-хуков.
    opts.env_remove.push_back(std::string(yv::statics::EnvVars::GIT_DIR));
    opts.env_remove.push_back(std::string(yv::statics::EnvVars::GIT_WORK_TREE));
    opts.env_remove.push_back(std::string(yv::statics::EnvVars::GIT_INDEX_FILE));
    opts.env_remove.push_back(std::string(yv::statics::EnvVars::GIT_OBJECT_DIRECTORY));
    opts.env_remove.push_back(std::string(yv::statics::EnvVars::GIT_ALTERNATE_OBJECT_DIRECTORIES));
    opts.env_remove.push_back(std::string(yv::statics::EnvVars::GIT_COMMON_DIR));

    // Отключаем интерактивные терминальные запросы, чтобы процесс не зависал под прогресс-баром.
    opts.env_set.emplace_back(std::string(yv::statics::EnvVars::GIT_TERMINAL_PROMPT), "0");

    if (settings.disable_ssl) {
        opts.env_set.emplace_back(std::string(yv::statics::EnvVars::GIT_SSL_NO_VERIFY), "true");
    }
    if (settings.offline) {
        opts.env_set.emplace_back(std::string(yv::statics::EnvVars::GIT_ALLOW_PROTOCOL), "file");
    }
}

std::optional<std::string> git_lfs_unavailable_reason() {
    if (std::getenv(std::string(yv::statics::EnvVars::UV_INTERNAL__TEST_LFS_DISABLED).c_str()) != nullptr) {
        return std::string(GIT_LFS_DISABLED_BY_ENV);
    }
    auto git = find_git_executable();
    if (!git.has_value()) {
        return "Git executable not found";
    }
    SubprocessOptions opts;
    configure_git_env(opts);
    SubprocessResult res = run_subprocess({git->string(), "lfs", "version"}, opts);
    if (!res.ok()) {
        return "Git LFS extension not available";
    }
    auto& rate = github_rate_limit_status();
    (void)rate;
    return std::nullopt;
}

bool is_git_lfs_available() {
    return !git_lfs_unavailable_reason().has_value();
}

// ============================================================
// Вспомогательные конфигурации подмодулей и редактирование ошибок
// ============================================================

DisplaySafeUrl remote_url_root(DisplaySafeUrl url) {
    url.set_path("/");
    url.set_query(std::nullopt);
    url.set_fragment(std::nullopt);
    return url;
}

std::vector<std::string> submodule_auth_config(const DisplaySafeUrl& original_remote_url) {
    std::vector<std::string> config;
    DisplaySafeUrl remote_url = original_remote_url.without_credentials();

    if (remote_url.to_raw_string() != original_remote_url.to_raw_string()) {
        DisplaySafeUrl safe_root = remote_url_root(remote_url);
        DisplaySafeUrl credentialed_root = remote_url_root(original_remote_url);

        if (safe_root.to_raw_string() != credentialed_root.to_raw_string()) {
            config.push_back("url." + credentialed_root.to_raw_string() +
                             ".insteadOf=" + safe_root.to_raw_string());
        }
    }
    return config;
}

std::vector<std::string> submodule_update_config(const DisplaySafeUrl& original_remote_url) {
    DisplaySafeUrl remote_url = original_remote_url.without_credentials();
    std::vector<std::string> config;
    config.push_back("remote.origin.url=" + remote_url.to_raw_string());

    auto auth = submodule_auth_config(original_remote_url);
    config.insert(config.end(), auth.begin(), auth.end());
    return config;
}

std::string redact_git_error_message(std::string_view message, const DisplaySafeUrl& url) {
    DisplaySafeUrl credentialed_root = remote_url_root(url);
    std::string step1 = url.redact_in(message);
    return credentialed_root.redact_in(step1);
}

// ============================================================
// GitRepository
// ============================================================

std::optional<GitRepository> GitRepository::try_open(const fs::path& path,
                                                     GitHttpSettings settings) {
    auto git = find_git_executable();
    if (!git.has_value()) {
        return std::nullopt;
    }
    // Указываем .git напрямую, чтобы rev-parse не подхватил внешний репозиторий при неполном кеше.
    SubprocessOptions opts = make_git_options(path, settings);
    SubprocessResult res = run_subprocess(
        {git->string(), "--git-dir=.git", "rev-parse"}, opts);
    if (!res.ok()) {
        return std::nullopt;
    }
    return GitRepository(path, settings);
}

GitRepository GitRepository::open(const fs::path& path, GitHttpSettings settings) {
    auto git = require_git();
    SubprocessOptions opts = make_git_options(path, settings);
    SubprocessResult res = run_subprocess(
        {git.string(), "--git-dir=.git", "rev-parse"}, opts);
    if (!res.ok()) {
        std::string msg = "failed to open Git repository at `" + path.string() + "`: " + res.stderr_str;
        throw GitError(GitErrorKind::CommandFailed, msg, res.exit_code, res.stdout_str, res.stderr_str);
    }
    return GitRepository(path, settings);
}

GitRepository GitRepository::init(const fs::path& path, GitHttpSettings settings) {
    auto git = require_git();
    std::error_code ec;
    fs::create_directories(path, ec);
    SubprocessOptions opts = make_git_options(path, settings);
    SubprocessResult res = run_subprocess({git.string(), "init"}, opts);
    if (!res.ok()) {
        std::string msg = "failed to initialize Git repository at `" + path.string() + "`: " + res.stderr_str;
        throw GitError(GitErrorKind::CommandFailed, msg, res.exit_code, res.stdout_str, res.stderr_str);
    }
    return GitRepository(path, settings);
}

std::optional<GitOid> GitRepository::rev_parse(std::string_view refname) const {
    auto git = find_git_executable();
    if (!git.has_value()) {
        return std::nullopt;
    }
    SubprocessOptions opts = make_git_options(path_, settings_);
    SubprocessResult res = run_subprocess(
        {git->string(), "rev-parse", std::string(refname)}, opts);
    if (!res.ok()) {
        return std::nullopt;
    }
    std::string trimmed = trim_end(res.stdout_str);
    try {
        return GitOid::parse(trimmed);
    } catch (const OidParseError&) {
        return std::nullopt;
    }
}

GitOid GitRepository::resolve(const GitReference& reference) const {
    std::optional<GitOid> oid;
    switch (reference.kind) {
        case GitReference::Kind::Tag:
            // ^0 разворачивает аннотированный тег и проверяет, что объект — коммит.
            oid = rev_parse("refs/remotes/origin/tags/" + reference.value + "^0");
            if (!oid.has_value()) {
                oid = rev_parse("refs/tags/" + reference.value + "^0");
            }
            break;
        case GitReference::Kind::Branch:
            oid = rev_parse("origin/" + reference.value + "^0");
            if (!oid.has_value()) {
                oid = rev_parse("refs/heads/" + reference.value + "^0");
            }
            break;
        case GitReference::Kind::BranchOrTag:
            oid = rev_parse("origin/" + reference.value + "^0");
            if (!oid.has_value()) {
                oid = rev_parse("refs/remotes/origin/tags/" + reference.value + "^0");
            }
            if (!oid.has_value()) {
                oid = rev_parse("refs/heads/" + reference.value + "^0");
            }
            if (!oid.has_value()) {
                oid = rev_parse("refs/tags/" + reference.value + "^0");
            }
            break;
        case GitReference::Kind::BranchOrTagOrCommit:
            oid = rev_parse("origin/" + reference.value + "^0");
            if (!oid.has_value()) {
                oid = rev_parse("refs/remotes/origin/tags/" + reference.value + "^0");
            }
            if (!oid.has_value()) {
                oid = rev_parse("refs/heads/" + reference.value + "^0");
            }
            if (!oid.has_value()) {
                oid = rev_parse("refs/tags/" + reference.value + "^0");
            }
            if (!oid.has_value()) {
                oid = rev_parse(reference.value + "^0");
            }
            break;
        case GitReference::Kind::DefaultBranch:
            oid = rev_parse("refs/remotes/origin/HEAD");
            if (!oid.has_value()) {
                oid = rev_parse("HEAD");
            }
            break;
        case GitReference::Kind::NamedRef:
            oid = rev_parse(reference.value + "^0");
            break;
        case GitReference::Kind::Commit:
            oid = rev_parse(reference.as_rev() + "^0");
            break;
    }

    if (!oid.has_value()) {
        std::string msg = "failed to find " + reference.kind_str() + " `" + reference.as_rev() + "`";
        throw GitError(GitErrorKind::CommandFailed, msg);
    }
    return *oid;
}

bool GitRepository::lfs_fsck_objects(std::string_view refname) const {
    if (!is_git_lfs_available()) {
        yv::warn_user("Git LFS is not available, skipping LFS fetch");
        return false;
    }
    auto git = require_git();
    SubprocessOptions opts = make_git_options(path_, settings_);
    // Команда из Git LFS 3.x (релиз 2021 года).
    SubprocessResult res = run_subprocess(
        {git.string(), "lfs", "fsck", "--objects", std::string(refname)}, opts);
    if (res.ok()) {
        return true;
    }

    std::string lfs_error = res.stderr_str + "\n" + res.stdout_str;
    if (lfs_error.find("unknown flag: --objects") != std::string::npos) {
        yv::warn_user_once(
            "Skipping Git LFS validation as Git LFS extension is outdated. "
            "Upgrade to `git-lfs>=3.0.2` or manually verify git-lfs objects were "
            "properly fetched after the current operation finishes.");
        return true;
    }
    return false;
}

// ============================================================
// Внутренний fetch для GitRepository
// ============================================================

namespace {

enum class RefspecStrategy {
    All,
    First,
};

SubprocessResult fetch_with_cli(const GitRepository& repo,
                                const DisplaySafeUrl& url,
                                const std::vector<std::string>& refspecs,
                                bool tags) {
    auto git = require_git();
    SubprocessOptions opts = make_git_options(repo.path(), repo.settings());

    std::vector<std::string> argv;
    argv.push_back(git.string());
    argv.push_back("fetch");
    if (tags) {
        argv.push_back("--tags");
    }
    argv.push_back("--force");
    argv.push_back("--update-head-ok");
    argv.push_back(url.to_raw_string());
    for (const auto& rs : refspecs) {
        argv.push_back(rs);
    }

    SubprocessResult res = run_subprocess(argv, opts);
    if (!res.ok()) {
        std::string combined = res.stderr_str + "\n" + res.stdout_str;
        if (repo.settings().offline &&
            combined.find("transport '") != std::string::npos &&
            combined.find("' not allowed") != std::string::npos) {
            throw GitError(
                GitErrorKind::TransportNotAllowed,
                "Remote Git fetches are not allowed because network connectivity is disabled (i.e., with `--offline`)");
        }

        std::string desc = "process didn't exit successfully: `git fetch";
        if (tags) desc += " --tags";
        desc += " --force --update-head-ok '" + url.to_raw_string() + "'";
        for (const auto& rs : refspecs) {
            desc += " '" + rs + "'";
        }
        desc += "` (" + detail::format_exit_status(res) + ")";
        desc += "\n--- stdout\n" + res.stdout_str + "\n--- stderr\n" + res.stderr_str;
        desc = redact_git_error_message(desc, url);
        throw GitError(GitErrorKind::CommandFailed, desc, res.exit_code, res.stdout_str, res.stderr_str);
    }
    return res;
}

} // namespace

void fetch_repository(const GitRepository& repo,
                      const DisplaySafeUrl& remote_url,
                      const GitReference& reference) {
    // Если ссылка уже является точным коммитом и присутствует локально — сеть не требуется.
    if (reference.kind == GitReference::Kind::Commit) {
        if (auto commit = reference.as_commit()) {
            auto local = repo.rev_parse(commit->as_str() + "^0");
            if (local.has_value() && *local == *commit) {
                return;
            }
        }
    }

    std::vector<std::string> refspecs;
    bool tags = false;
    RefspecStrategy strategy = RefspecStrategy::All;

    switch (reference.kind) {
        case GitReference::Kind::Branch:
            refspecs.push_back("+refs/heads/" + reference.value +
                               ":refs/remotes/origin/" + reference.value);
            break;
        case GitReference::Kind::Tag:
            refspecs.push_back("+refs/tags/" + reference.value +
                               ":refs/remotes/origin/tags/" + reference.value);
            break;
        case GitReference::Kind::BranchOrTag:
            refspecs.push_back("+refs/heads/" + reference.value +
                               ":refs/remotes/origin/" + reference.value);
            refspecs.push_back("+refs/tags/" + reference.value +
                               ":refs/remotes/origin/tags/" + reference.value);
            strategy = RefspecStrategy::First;
            break;
        case GitReference::Kind::BranchOrTagOrCommit:
            refspecs.push_back("+refs/heads/*:refs/remotes/origin/*");
            refspecs.push_back("+HEAD:refs/remotes/origin/HEAD");
            tags = true;
            break;
        case GitReference::Kind::DefaultBranch:
            refspecs.push_back("+HEAD:refs/remotes/origin/HEAD");
            break;
        case GitReference::Kind::NamedRef:
            refspecs.push_back("+" + reference.value + ":" + reference.value);
            break;
        case GitReference::Kind::Commit:
            refspecs.push_back("+" + reference.as_rev() + ":refs/commit/" + reference.as_rev());
            break;
    }

    if (strategy == RefspecStrategy::All) {
        fetch_with_cli(repo, remote_url, refspecs, tags);
        return;
    }

    // Стратегия First: пробуем по очереди, останавливаемся на первом успешном refspec.
    std::optional<GitError> last_error;
    bool succeeded = false;
    for (const auto& refspec : refspecs) {
        try {
            fetch_with_cli(repo, remote_url, {refspec}, tags);
            succeeded = true;
            break;
        } catch (const GitError& err) {
            last_error = err;
        }
    }
    if (!succeeded && last_error.has_value()) {
        throw *last_error;
    }
}

bool fetch_lfs(const GitRepository& repo,
               const DisplaySafeUrl& url,
               const GitOid& revision) {
    if (!is_git_lfs_available()) {
        return false;
    }
    auto git = require_git();
    SubprocessOptions opts = make_git_options(
        repo.path(),
        repo.settings(),
        {},
        {std::string(yv::statics::EnvVars::GIT_LFS_SKIP_SMUDGE)});

    std::vector<std::string> argv = {
        git.string(),
        "lfs",
        "fetch",
        url.to_raw_string(),
        revision.as_str(),
    };

    SubprocessResult res = run_subprocess(argv, opts);
    if (!res.ok()) {
        std::string desc = "process didn't exit successfully: `git lfs fetch '" + url.to_raw_string() +
                           "' '" + revision.as_str() + "'` (" + detail::format_exit_status(res) + ")";
        desc += "\n--- stdout\n" + res.stdout_str + "\n--- stderr\n" + res.stderr_str;
        desc = redact_git_error_message(desc, url);
        throw GitError(GitErrorKind::CommandFailed, desc, res.exit_code, res.stdout_str, res.stderr_str);
    }

    // Явно проверяем наличие LFS-объектов, чтобы не дать ложного ощущения успеха.
    return repo.lfs_fsck_objects(revision.as_str());
}

// ============================================================
// GitRemote
// ============================================================

GitDatabase GitRemote::db_at(const fs::path& db_path, GitHttpSettings settings) const {
    GitRepository repo = GitRepository::open(db_path, settings);
    return GitDatabase(*this, std::move(repo), std::nullopt);
}

std::optional<GitDatabase> GitRemote::try_db_at(const fs::path& db_path,
                                                GitHttpSettings settings) const {
    auto repo = GitRepository::try_open(db_path, settings);
    if (!repo.has_value()) {
        return std::nullopt;
    }
    return GitDatabase(*this, std::move(*repo), std::nullopt);
}

std::pair<GitDatabase, GitOid> GitRemote::checkout(const fs::path& into,
                                                   std::optional<GitDatabase> db,
                                                   const GitReference& reference,
                                                   std::optional<GitOid> locked_rev,
                                                   GitHttpSettings settings,
                                                   bool with_lfs) const {
    GitReference effective_ref = locked_rev.has_value() ? GitReference::Commit(*locked_rev) : reference;

    if (db.has_value()) {
        try {
            fetch_repository(db->repo(), url_, effective_ref);
        } catch (const GitError& err) {
            throw err.with_context("failed to fetch into: " + yv::fs_util::user_display(into));
        }

        try {
            GitOid rev = db->repo().resolve(effective_ref);
            if (with_lfs) {
                bool lfs_ready = false;
                try {
                    lfs_ready = fetch_lfs(db->repo(), url_, rev);
                } catch (const GitError& err) {
                    throw err.with_context("failed to fetch LFS objects at " + rev.as_str());
                }
                return {db->with_lfs_ready(lfs_ready), rev};
            }
            return {*db, rev};
        } catch (const GitError&) {
            // Если разрешить ревизию не удалось, пересоздаём базу данных с нуля ниже.
        }
    }

    // Пересоздаём базу с нуля для обработки повреждённых репозиториев.
    std::error_code ec;
    fs::remove_all(into, ec);
    fs::create_directories(into, ec);

    GitRepository repo = GitRepository::init(into, settings);
    try {
        fetch_repository(repo, url_, effective_ref);
    } catch (const GitError& err) {
        throw err.with_context("failed to clone into: " + yv::fs_util::user_display(into));
    }

    GitOid rev = repo.resolve(effective_ref);
    std::optional<bool> lfs_ready = std::nullopt;
    if (with_lfs) {
        try {
            lfs_ready = fetch_lfs(repo, url_, rev);
        } catch (const GitError& err) {
            throw err.with_context("failed to fetch LFS objects at " + rev.as_str());
        }
    }

    return {GitDatabase(*this, std::move(repo), lfs_ready), rev};
}

// ============================================================
// GitDatabase
// ============================================================

GitCheckout GitDatabase::copy_to(const GitOid& rev, const fs::path& destination) const {
    // Если существующий checkout свежий, переиспользуем его без повторного клонирования.
    auto existing_repo = GitRepository::try_open(destination, repo_.settings());
    if (existing_repo.has_value()) {
        GitCheckout candidate(rev, std::move(*existing_repo));
        if (candidate.is_fresh()) {
            return candidate.with_lfs_ready(lfs_ready_);
        }
    }
    return GitCheckout::clone_into(destination, *this, rev, remote_.url());
}

std::string GitDatabase::to_short_id(const GitOid& revision) const {
    auto git = require_git();
    SubprocessOptions opts = make_git_options(repo_.path(), repo_.settings());
    SubprocessResult res = run_subprocess(
        {git.string(), "rev-parse", "--short", revision.as_str()}, opts);
    if (!res.ok()) {
        throw GitError(GitErrorKind::CommandFailed,
                       "failed to resolve short id for `" + revision.as_str() + "`: " + res.stderr_str,
                       res.exit_code, res.stdout_str, res.stderr_str);
    }
    return trim_end(res.stdout_str);
}

bool GitDatabase::contains(const GitOid& oid) const {
    auto commit = repo_.rev_parse(oid.as_str() + "^0");
    return commit.has_value() && *commit == oid;
}

bool GitDatabase::contains_lfs_artifacts(const GitOid& oid) const {
    return repo_.lfs_fsck_objects(oid.as_str() + "^0");
}

// ============================================================
// GitCheckout
// ============================================================

GitCheckout GitCheckout::clone_into(const fs::path& into,
                                    const GitDatabase& database,
                                    const GitOid& revision,
                                    const DisplaySafeUrl& original_remote_url) {
    // Инвалидируем отметку готовности до замены каталога checkout'а.
    std::error_code ec;
    fs::path ok_marker = into;
    ok_marker.replace_extension(kCheckoutReadyExtension);
    fs::remove(ok_marker, ec);

    fs::path dirname = into.parent_path();
    if (!dirname.empty()) {
        fs::create_directories(dirname, ec);
    }
    fs::remove_all(into, ec);

    auto git = require_git();
    SubprocessOptions opts = make_git_options(
        dirname.empty() ? fs::path(".") : dirname, database.repo().settings());

    // Локальный клон с hardlinks (быстро); при неудаче — откат без hardlinks.
    std::string db_path_str = yv::fs_util::simplified_display(database.repo().path());
    std::string into_str = yv::fs_util::simplified_display(into);

    SubprocessResult res = run_subprocess(
        {git.string(), "clone", "--local", db_path_str, into_str}, opts);
    if (!res.ok()) {
        SubprocessResult fallback = run_subprocess(
            {git.string(), "clone", "--no-hardlinks", db_path_str, into_str}, opts);
        if (!fallback.ok()) {
            std::string msg = "failed to clone into `" + into_str + "`: " + fallback.stderr_str;
            throw GitError(GitErrorKind::CommandFailed, msg, fallback.exit_code,
                           fallback.stdout_str, fallback.stderr_str);
        }
    }

    GitRepository repo = GitRepository::open(into, database.repo().settings());
    GitCheckout checkout(revision, std::move(repo));
    std::optional<bool> lfs_ready = checkout.reset(database.lfs_ready(), original_remote_url);
    return checkout.with_lfs_ready(lfs_ready);
}

bool GitCheckout::is_fresh() const {
    auto head = repo_.rev_parse("HEAD");
    if (!head.has_value() || *head != revision_) {
        return false;
    }
    fs::path marker = repo_.path();
    marker.replace_extension(kCheckoutReadyExtension);
    return fs::exists(marker);
}

std::optional<bool> GitCheckout::reset(std::optional<bool> with_lfs,
                                       const DisplaySafeUrl& original_remote_url) const {
    auto git = require_git();
    // При отключённом LFS пропускаем smudge-фильтры, которые могли бы сработать на reset.
    std::string lfs_skip_smudge = (with_lfs == std::optional<bool>(true)) ? "0" : "1";
    std::vector<std::pair<std::string, std::string>> lfs_env = {
        {std::string(yv::statics::EnvVars::GIT_LFS_SKIP_SMUDGE), lfs_skip_smudge},
    };

    // Жёсткий сброс на нужную ревизию.
    {
        SubprocessOptions opts = make_git_options(repo_.path(), repo_.settings(), lfs_env);
        run_git_checked({"reset", "--hard", revision_.as_str()}, opts, original_remote_url);
    }

    // Инициализация прямых подмодулей с оригинальным URL (без записи креденшелов в конфиг).
    {
        std::vector<std::string> args;
        for (const auto& cfg : submodule_update_config(original_remote_url)) {
            args.push_back("-c");
            args.push_back(cfg);
        }
        args.push_back("submodule");
        args.push_back("update");
        args.push_back("--init");
        SubprocessOptions opts = make_git_options(repo_.path(), repo_.settings(), lfs_env);
        run_git_checked(args, opts, original_remote_url);
    }

    // Рекурсивное обновление вложенных подмодулей с transients rewrite креденшелов.
    {
        std::vector<std::string> args;
        for (const auto& cfg : submodule_auth_config(original_remote_url)) {
            args.push_back("-c");
            args.push_back(cfg);
        }
        args.push_back("submodule");
        args.push_back("update");
        args.push_back("--recursive");
        args.push_back("--init");
        SubprocessOptions opts = make_git_options(repo_.path(), repo_.settings(), lfs_env);
        run_git_checked(args, opts, original_remote_url);
    }

    // Проверка LFS-объектов после сброса.
    std::optional<bool> lfs_validation = std::nullopt;
    if (with_lfs.has_value()) {
        if (!*with_lfs) {
            lfs_validation = false;
        } else {
            lfs_validation = repo_.lfs_fsck_objects(revision_.as_str());
        }
    }

    // Маркер .ok создаётся только после успешного завершения всех шагов.
    if (!with_lfs.has_value() || lfs_validation == std::optional<bool>(true)) {
        fs::path marker = repo_.path();
        marker.replace_extension(kCheckoutReadyExtension);
        std::error_code ec;
        fs::create_directories(marker.parent_path(), ec);
        std::ofstream marker_file(marker);
        if (!marker_file) {
            throw GitError(GitErrorKind::CheckoutMismatch,
                           "failed to create checkout readiness marker `" + marker.string() + "`");
        }
    }

    return lfs_validation;
}

// ============================================================
// Обратная совместимость со старым API yv::git
// ============================================================

bool clone(const GitUrl& url, const fs::path& dest) {
    auto git = find_git_executable();
    if (!git.has_value()) {
        return false;
    }
    SubprocessOptions opts;
    configure_git_env(opts);
    std::string repo_url = url.url().has_host() ? url.url().to_raw_string() : url.repository;
    SubprocessResult res = run_subprocess(
        {git->string(), "clone", "--depth", "1", repo_url, dest.string()}, opts);
    return res.ok();
}

bool fetch(const fs::path& repo) {
    auto git = find_git_executable();
    if (!git.has_value()) {
        return false;
    }
    SubprocessOptions opts;
    configure_git_env(opts);
    opts.cwd = repo;
    SubprocessResult res = run_subprocess(
        {git->string(), "fetch", "--depth", "1"}, opts);
    return res.ok();
}

std::optional<std::string> current_revision(const fs::path& repo) {
    auto git = find_git_executable();
    if (!git.has_value()) {
        return std::nullopt;
    }
    SubprocessOptions opts;
    configure_git_env(opts);
    opts.cwd = repo;
    SubprocessResult res = run_subprocess(
        {git->string(), "rev-parse", "HEAD"}, opts);
    if (!res.ok()) {
        return std::nullopt;
    }
    std::string trimmed = trim_end(res.stdout_str);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    return trimmed;
}

} // namespace yv::git
