#include "yv/git.hpp"
#include "yv/version.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace yv::git {

namespace {

/// Удалить пробельные символы в начале и конце строки.
std::string trim_whitespace(std::string_view s) {
    std::size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    std::size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return std::string(s.substr(start, end - start));
}

/// Выполнить HTTP GET через CLI `curl` без шелл-интерполяции (для GitHub fast path).
std::pair<int, std::string> curl_http_get(
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& headers) {
    auto curl = yv::fs_util::which("curl");
    if (!curl.has_value()) {
        return {0, ""};
    }

    std::vector<std::string> argv;
    argv.push_back(curl->string());
    argv.push_back("-sS");
    argv.push_back("-w");
    argv.push_back("\n%{http_code}");
    for (const auto& [k, v] : headers) {
        argv.push_back("-H");
        argv.push_back(k + ": " + v);
    }
    argv.push_back(url);

    yv::unix_util::SubprocessOptions opts;
    opts.timeout_ms = 15000;
    yv::unix_util::SubprocessResult res = yv::unix_util::run_subprocess(argv, opts);
    if (res.exec_failed || res.exit_code != 0) {
        return {0, ""};
    }

    std::string out = res.stdout_str;
    auto nl = out.rfind('\n');
    if (nl == std::string::npos) {
        return {0, ""};
    }
    std::string status_str = trim_whitespace(out.substr(nl + 1));
    int status_code = 0;
    try {
        status_code = std::stoi(status_str);
    } catch (...) {
        status_code = 0;
    }
    return {status_code, out.substr(0, nl)};
}

} // namespace

// ============================================================
// GitResolver
// ============================================================

GitResolver::GitResolver() : state_(std::make_shared<SharedState>()) {}

std::string GitResolver::reference_key(const RepositoryReference& ref) {
    std::string key = ref.url.str();
    key.push_back('\0');
    key += ref.reference.kind_str();
    key.push_back('\0');
    key += ref.reference.value;
    return key;
}

std::shared_ptr<std::mutex> GitResolver::mutex_for_lock_path(const std::string& lock_path) const {
    std::lock_guard<std::mutex> guard(state_->lock_mutex);
    auto it = state_->lock_mutexes.find(lock_path);
    if (it == state_->lock_mutexes.end()) {
        auto m = std::make_shared<std::mutex>();
        state_->lock_mutexes.emplace(lock_path, m);
        return m;
    }
    return it->second;
}

void GitResolver::insert(const RepositoryReference& reference, GitOid sha) const {
    std::lock_guard<std::mutex> lock(state_->map_mutex);
    state_->resolved.insert_or_assign(reference_key(reference), std::move(sha));
}

std::optional<GitOid> GitResolver::get(const RepositoryReference& reference) const {
    std::lock_guard<std::mutex> lock(state_->map_mutex);
    auto it = state_->resolved.find(reference_key(reference));
    if (it == state_->resolved.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<GitOid> GitResolver::get_precise(const GitUrl& url) const {
    if (auto precise = url.precise()) {
        return precise;
    }
    return get(RepositoryReference::from_git_url(url));
}

std::optional<GitOid> GitResolver::github_fast_path(
    const GitUrl& url,
    const std::function<std::pair<int, std::string>(
        const std::string&,
        const std::vector<std::pair<std::string, std::string>>&)>& fetcher) const {
    if (std::getenv(std::string(yv::statics::EnvVars::UV_NO_GITHUB_FAST_PATH).c_str()) != nullptr) {
        return std::nullopt;
    }

    // Если URL уже точный или коммит известен резолверу — возвращаем немедленно.
    if (auto precise = get_precise(url)) {
        return precise;
    }

    // Fast path поддерживается только для URL GitHub.
    auto gh = GitHubRepository::parse(url.url());
    if (!gh.has_value()) {
        return std::nullopt;
    }

    // Учитываем активный rate limit GitHub (HTTP 403/429).
    if (github_rate_limit_status().is_active()) {
        return std::nullopt;
    }

    std::string reference = url.git_reference().as_url_rev().value_or("HEAD");
    const char* env_base = std::getenv(std::string(yv::statics::EnvVars::UV_GITHUB_FAST_PATH_URL).c_str());
    std::string api_base = (env_base != nullptr && *env_base != '\0')
                               ? std::string(env_base)
                               : std::string("https://api.github.com/repos");
    std::string api_url = api_base + "/" + gh->owner + "/" + gh->repo + "/commits/" + reference;

    std::vector<std::pair<std::string, std::string>> headers = {
        {"Accept", "application/vnd.github.3.sha"},
        {"User-Agent",
         std::string("uv/") + yv::version() + " (+https://github.com/astral-sh/uv)"},
    };

    auto [status, body] = fetcher(api_url, headers);
    if (status < 200 || status >= 300) {
        if (GitRateLimit::is_github_rate_limited(status)) {
            github_rate_limit_status().activate();
        }
        return std::nullopt;
    }

    std::string trimmed = trim_whitespace(body);
    GitOid precise;
    try {
        precise = GitOid::parse(trimmed);
    } catch (const OidParseError& e) {
        throw GitResolverError(GitResolverErrorKind::Git,
                               std::string("failed to parse commit SHA from GitHub: ") + e.what());
    }

    // Проверяем согласованность с полным коммитом (если он задан).
    auto updated = url.with_precise(precise);
    if (std::holds_alternative<GitUrlParseError>(updated)) {
        throw GitResolverError(GitResolverErrorKind::Git,
                               std::get<GitUrlParseError>(updated).what());
    }

    // Кешируем разрешённый коммит в памяти для последующих fetch.
    insert(RepositoryReference::from_git_url(url), precise);
    return precise;
}

std::optional<GitOid> GitResolver::github_fast_path(const GitUrl& url) const {
    return github_fast_path(url, curl_http_get);
}

Fetch GitResolver::fetch(const GitUrl& url,
                         GitHttpSettings http_settings,
                         const fs::path& cache,
                         std::shared_ptr<Reporter> reporter) const {
    RepositoryReference reference = RepositoryReference::from_git_url(url);

    // Если точный коммит уже известен, используем его для согласованности в рамках процесса.
    GitUrl effective_url = url;
    if (auto precise = get(reference)) {
        auto updated = url.with_precise(*precise);
        if (std::holds_alternative<GitUrlParseError>(updated)) {
            throw GitResolverError(GitResolverErrorKind::Git,
                                   std::get<GitUrlParseError>(updated).what());
        }
        effective_url = std::get<GitUrl>(std::move(updated));
    }

    // Межпроцессная блокировка каталога кеша репозитория.
    fs::path lock_dir = cache / "locks";
    std::error_code ec;
    fs::create_directories(lock_dir, ec);
    if (ec) {
        throw GitResolverError(GitResolverErrorKind::Io,
                               "failed to create lock directory `" + lock_dir.string() + "`: " +
                                   ec.message(),
                               std::nullopt, true);
    }

    yv::cache_key::GitUpstreamUrl upstream(effective_url.url());
    std::string digest = yv::cache_key::cache_digest(upstream);
    fs::path lock_path = lock_dir / digest;

    yv::fs_util::LockedFile file_lock;
    try {
        file_lock = yv::fs_util::LockedFile::acquire(lock_path,
                                                     yv::fs_util::LockedFileMode::Exclusive,
                                                     effective_url.repository);
    } catch (const yv::fs_util::LockedFileError& e) {
        throw GitResolverError(GitResolverErrorKind::LockedFile, e.what());
    }

    // Внутрипроцессная дедупликация по тому же пути блокировки.
    auto process_mutex = mutex_for_lock_path(lock_path.string());
    std::lock_guard<std::mutex> process_guard(*process_mutex);

    // Повторная проверка кеша после получения блокировки: другой поток мог уже разрешить коммит.
    if (auto precise = get(reference)) {
        auto updated = url.with_precise(*precise);
        if (std::holds_alternative<GitUrlParseError>(updated)) {
            throw GitResolverError(GitResolverErrorKind::Git,
                                   std::get<GitUrlParseError>(updated).what());
        }
        effective_url = std::get<GitUrl>(std::move(updated));
    }

    GitSource source(effective_url, cache, http_settings);
    if (reporter) {
        source.with_reporter(std::move(reporter));
    }

    Fetch fetch_result = [&]() {
        try {
            return source.fetch();
        } catch (const GitError& e) {
            throw GitResolverError(GitResolverErrorKind::Git, e.what());
        }
    }();

    // Сохраняем разрешённый коммит для всех последующих обращений в этом процессе.
    if (auto precise = fetch_result.git().precise()) {
        insert(reference, *precise);
    }

    return fetch_result;
}

std::optional<GitUrl> GitResolver::precise(const GitUrl& url) const {
    auto p = get_precise(url);
    if (!p.has_value()) {
        return std::nullopt;
    }
    auto updated = url.with_precise(*p);
    if (std::holds_alternative<GitUrl>(updated)) {
        return std::get<GitUrl>(std::move(updated));
    }
    return std::nullopt;
}

bool GitResolver::same_ref(const GitUrl& a, const GitUrl& b) const {
    RepositoryReference a_ref = RepositoryReference::from_git_url(a);
    RepositoryReference b_ref = RepositoryReference::from_git_url(b);

    if (a_ref.url != b_ref.url) {
        return false;
    }
    if (a_ref.reference == b_ref.reference) {
        return true;
    }

    auto a_precise = a.precise().has_value() ? a.precise() : get(a_ref);
    if (!a_precise.has_value()) {
        return false;
    }
    auto b_precise = b.precise().has_value() ? b.precise() : get(b_ref);
    if (!b_precise.has_value()) {
        return false;
    }
    return *a_precise == *b_precise;
}

} // namespace yv::git
