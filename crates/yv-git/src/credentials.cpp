#include "yv/git.hpp"

#include <mutex>
#include <unordered_map>

namespace yv::git {
namespace {

// Глобальное хранилище учётных данных Git для текущего процесса.
struct GlobalGitStore {
    std::mutex mutex;
    std::unordered_map<std::string, yv::auth::Credentials> entries;
};

GlobalGitStore& global_git_store() {
    static GlobalGitStore store;
    return store;
}

} // namespace

void GitCredentials::store_credentials(const yv::cache_key::GitUpstreamUrl& url,
                                       yv::auth::Credentials credentials) {
    auto& store = global_git_store();
    std::lock_guard<std::mutex> lock(store.mutex);
    store.entries.insert_or_assign(url.str(), std::move(credentials));
}

void GitCredentials::store_credentials(const DisplaySafeUrl& url,
                                       yv::auth::Credentials credentials) {
    yv::cache_key::GitUpstreamUrl upstream(url);
    store_credentials(upstream, std::move(credentials));
}

std::optional<yv::auth::Credentials> GitCredentials::get_credentials(
    const yv::cache_key::GitUpstreamUrl& url) {
    auto& store = global_git_store();
    std::lock_guard<std::mutex> lock(store.mutex);
    auto it = store.entries.find(url.str());
    if (it == store.entries.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<yv::auth::Credentials> GitCredentials::get_credentials(
    const DisplaySafeUrl& url) {
    yv::cache_key::GitUpstreamUrl upstream(url);
    return get_credentials(upstream);
}

bool GitCredentials::store_credentials_from_url(const DisplaySafeUrl& url) {
    // Извлекаем учётные данные напрямую (может бросить CredentialsFromUrlError).
    auto creds_opt = yv::auth::Credentials::from_url(url);
    if (!creds_opt.has_value()) {
        return false;
    }
    // Сохраняем под каноническим ключом upstream (без креденшелов).
    DisplaySafeUrl clean_url = url.without_credentials();
    yv::cache_key::GitUpstreamUrl upstream(clean_url);
    store_credentials(upstream, *creds_opt);
    return true;
}

bool GitCredentials::store_credentials_from_url(std::string_view url) {
    try {
        DisplaySafeUrl parsed = DisplaySafeUrl::parse_relaxed(url);
        return store_credentials_from_url(parsed);
    } catch (const yv::auth::CredentialsFromUrlError&) {
        throw;
    } catch (const DisplaySafeUrlError&) {
        return false;
    }
}

DisplaySafeUrl GitCredentials::apply_to_url(const DisplaySafeUrl& url) {
    DisplaySafeUrl clean = url.without_credentials();
    yv::cache_key::GitUpstreamUrl upstream(clean);
    auto creds = get_credentials(upstream);
    if (!creds.has_value()) {
        return url;
    }

    DisplaySafeUrl result = url;
    if (auto user = creds->username()) {
        result.set_username(*user);
    }
    if (auto pass = creds->password_str()) {
        result.set_password(*pass);
    }
    if (creds->kind() == yv::auth::Credentials::Kind::Basic &&
        !creds->username().has_value() && creds->password_str().has_value()) {
        // Учётные данные только с паролем: устанавливаем пустой username.
        result.set_username("");
        result.set_password(*creds->password_str());
    }
    return result;
}

void GitCredentials::clear() {
    auto& store = global_git_store();
    std::lock_guard<std::mutex> lock(store.mutex);
    store.entries.clear();
}

} // namespace yv::git
