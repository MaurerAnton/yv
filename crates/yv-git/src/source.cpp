#include "yv/git.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <system_error>

namespace yv::git {

void Fetch::check_lfs() const {
    if (git_.lfs() != GitLfs::Enabled || lfs_ready_) {
        return;
    }
    if (!is_git_lfs_available()) {
        throw GitError(
            GitErrorKind::GitLfsNotFound,
            "Git LFS extension not found. Ensure that Git LFS is installed and available.");
    }
    throw GitError(
        GitErrorKind::GitLfsNotConfigured,
        "Is Git LFS configured? Run `git lfs install` to initialize Git LFS.");
}

Fetch GitSource::fetch() const {
    const bool lfs_requested = (git_.lfs() == GitLfs::Enabled);

    // Сегмент пути в базе данных Git: хеш канонического URL репозитория.
    yv::cache_key::GitUpstreamUrl upstream(git_.url());
    std::string repository_digest = yv::cache_key::cache_digest(upstream);
    fs::path db_path = cache_ / "db" / repository_digest;

    // Применяем сохранённые учётные данные к URL, если они есть в глобальном хранилище.
    DisplaySafeUrl remote_url = GitCredentials::apply_to_url(git_.url());

    GitRemote git_remote(remote_url);
    auto maybe_db = git_remote.try_db_at(db_path, settings_);

    std::optional<GitDatabase> db;
    GitOid actual_rev;
    std::optional<std::size_t> maybe_task;

    bool reused_existing = false;
    if (git_.precise().has_value() && maybe_db.has_value()) {
        GitOid rev = *git_.precise();
        if (maybe_db->contains(rev) &&
            (!lfs_requested || maybe_db->contains_lfs_artifacts(rev))) {
            // Имеем заблокированную ревизию и готовую локальную базу — сеть не нужна.
            db = maybe_db->with_lfs_ready(lfs_requested ? std::optional<bool>(true)
                                                        : std::nullopt);
            actual_rev = rev;
            reused_existing = true;
        }
    }

    if (!reused_existing) {
        if (reporter_) {
            maybe_task = reporter_->on_checkout_start(git_remote.url(),
                                                      git_.git_reference().as_rev());
        }
        auto outcome = git_remote.checkout(db_path,
                                           std::move(maybe_db),
                                           git_.git_reference(),
                                           git_.precise(),
                                           settings_,
                                           lfs_requested);
        db = std::move(outcome.first);
        actual_rev = std::move(outcome.second);
    }

    // Валидируем разрешённый коммит перед checkout'ом его содержимого.
    auto updated = git_.with_precise(actual_rev);
    if (std::holds_alternative<GitUrlParseError>(updated)) {
        const auto& err = std::get<GitUrlParseError>(updated);
        throw GitError(GitErrorKind::CheckoutMismatch, err.what());
    }
    GitUrl git = std::get<GitUrl>(std::move(updated));

    // Короткий ID используется вместо полного хеша для сокращения длины путей на Windows.
    std::string short_id = db->to_short_id(actual_rev);
    fs::path checkout_path = cache_ / "checkouts" / upstream.checkout_digest(lfs_requested) / short_id;

    // Копируем ревизию из базы данных в изолированный каталог checkout'а.
    GitCheckout checkout = db->copy_to(actual_rev, checkout_path);

    if (maybe_task.has_value() && reporter_) {
        reporter_->on_checkout_complete(remote_url, actual_rev.as_str(), *maybe_task);
    }

    return Fetch(std::move(git), checkout_path, checkout.lfs_ready().value_or(false));
}

} // namespace yv::git
