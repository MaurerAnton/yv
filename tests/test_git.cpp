#include "yv/git_types.hpp"
#include "yv/git.hpp"
#include "yv/fs.hpp"
#include "yv/unix.hpp"

#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace yv::git;
namespace fs = std::filesystem;

namespace {

// Выполнить git-команду в каталоге repo через безопасный run_subprocess.
void run_git_local(const std::vector<std::string>& args, const fs::path& repo) {
    auto git = find_git_executable();
    assert(git.has_value());
    std::vector<std::string> argv;
    argv.push_back(git->string());
    argv.insert(argv.end(), args.begin(), args.end());
    yv::unix_util::SubprocessOptions opts;
    opts.cwd = repo;
    yv::unix_util::run_subprocess(argv, opts);
}

// Построить локальный репозиторий с двумя коммитами, веткой feature и тегом v1.0.
fs::path create_local_git_repo(const fs::path& dir) {
    fs::create_directories(dir);
    run_git_local({"init"}, dir);
    run_git_local({"config", "user.name", "Yv Test"}, dir);
    run_git_local({"config", "user.email", "yv-test@example.com"}, dir);
    run_git_local({"checkout", "-B", "main"}, dir);

    fs::path file1 = dir / "hello.txt";
    yv::fs_util::write_atomic(file1, "hello world\n");
    run_git_local({"add", "hello.txt"}, dir);
    run_git_local({"commit", "-m", "initial commit"}, dir);

    // Второй коммит и ветка feature с отдельным файлом.
    run_git_local({"checkout", "-b", "feature"}, dir);
    yv::fs_util::write_atomic(dir / "feature.txt", "feature content\n");
    run_git_local({"add", "feature.txt"}, dir);
    run_git_local({"commit", "-m", "feature commit"}, dir);
    run_git_local({"tag", "v1.0"}, dir);

    run_git_local({"checkout", "main"}, dir);
    yv::fs_util::write_atomic(dir / "second.txt", "second commit\n");
    run_git_local({"add", "second.txt"}, dir);
    run_git_local({"commit", "-m", "second main commit"}, dir);

    return dir;
}

void test_parse_git_url_simple() {
    auto u = parse_git_url("https://github.com/user/repo.git");
    assert(u.repository == "https://github.com/user/repo.git");
    assert(!u.reference.has_value());
    std::cout << "  PASS: simple git URL" << std::endl;
}

void test_parse_git_url_with_ref() {
    auto u = parse_git_url("https://github.com/user/repo.git@v1.0");
    assert(u.repository == "https://github.com/user/repo.git");
    assert(u.reference.value_or("") == "v1.0");
    std::cout << "  PASS: git URL with reference" << std::endl;
}

void test_git_plus_prefix() {
    auto u = parse_git_url("git+https://github.com/user/repo.git");
    assert(u.repository == "https://github.com/user/repo.git");
    std::cout << "  PASS: git+ prefix stripped" << std::endl;
}

void test_to_string() {
    GitUrl u{"https://github.com/user/repo.git", std::string("v2.0"), std::nullopt};
    auto s = to_string(u);
    assert(s.find("v2.0") != std::string::npos);
    std::cout << "  PASS: to_string with ref" << std::endl;
}

void test_git_env_and_submodule_config() {
    auto git = find_git_executable();
    assert(git.has_value());

    yv::unix_util::SubprocessOptions opts;
    configure_git_env(opts, GitHttpSettings{}.with_disabled_ssl(true).with_offline(true));
    bool has_terminal_prompt_zero = false;
    bool has_skip_ssl = false;
    bool has_allow_protocol_file = false;
    for (const auto& [k, v] : opts.env_set) {
        if (k == "GIT_TERMINAL_PROMPT" && v == "0") has_terminal_prompt_zero = true;
        if (k == "GIT_SSL_NO_VERIFY" && v == "true") has_skip_ssl = true;
        if (k == "GIT_ALLOW_PROTOCOL" && v == "file") has_allow_protocol_file = true;
    }
    assert(has_terminal_prompt_zero);
    assert(has_skip_ssl);
    assert(has_allow_protocol_file);

    bool removes_git_dir = false;
    for (const auto& r : opts.env_remove) {
        if (r == "GIT_DIR") removes_git_dir = true;
    }
    assert(removes_git_dir);

    // Проверка эквивалентности апстрим-тестам submodule_update_config.
        yv::DisplaySafeUrl url1 =     yv::DisplaySafeUrl::parse("https://user:password@example.com/org/repo.git");
    auto cfg1 = submodule_update_config(url1);
    assert(cfg1.size() == 2);
    assert(cfg1[0] == "remote.origin.url=https://example.com/org/repo.git");
    assert(cfg1[1] ==
           "url.https://user:password@example.com/.insteadOf=https://example.com/");

        yv::DisplaySafeUrl url2 =     yv::DisplaySafeUrl::parse("ssh://git@example.com/org/repo.git");
    auto cfg2 = submodule_update_config(url2);
    assert(cfg2.size() == 1);
    assert(cfg2[0] == "remote.origin.url=ssh://git@example.com/org/repo.git");

    // Проверка редактирования учётных данных в тексте ошибки.
        yv::DisplaySafeUrl secret_url =     yv::DisplaySafeUrl::parse("https://git:secret-token@example.com/org/repo.git");
    std::string raw_err = "fatal: Authentication failed for '" + secret_url.to_raw_string() + "'";
    std::string redacted = redact_git_error_message(raw_err, secret_url);
    assert(redacted.find("secret-token") == std::string::npos);
    assert(redacted.find("git:****@example.com") != std::string::npos);

    std::cout << "  PASS: git env, submodule config and error redaction" << std::endl;
}

void test_rate_limit_and_credentials() {
    // Rate limit status tracker.
    auto& rl = github_rate_limit_status();
    rl.reset();
    assert(!rl.is_active());
    rl.activate();
    assert(rl.is_active());
    assert(!GitRateLimit::is_github_rate_limited(200));
    assert(GitRateLimit::is_github_rate_limited(403));
    assert(GitRateLimit::is_github_rate_limited(429));
    rl.reset();
    assert(!rl.is_active());

    // Глобальное хранилище учётных данных Git.
    GitCredentials::clear();
        yv::DisplaySafeUrl raw_url =     yv::DisplaySafeUrl::parse("https://alice:secret123@git.example.com/org/repo.git");
    bool stored = GitCredentials::store_credentials_from_url(raw_url);
    assert(stored);

        yv::DisplaySafeUrl clean_url =     yv::DisplaySafeUrl::parse("https://git.example.com/org/repo.git");
    auto creds = GitCredentials::get_credentials(clean_url);
    assert(creds.has_value());
    assert(creds->username().value_or("") == "alice");
    assert(creds->password_str().value_or("") == "secret123");

        yv::DisplaySafeUrl applied = GitCredentials::apply_to_url(clean_url);
    assert(applied.to_raw_string().find("alice:secret123@") != std::string::npos);

    GitCredentials::clear();
    assert(!GitCredentials::get_credentials(clean_url).has_value());
    std::cout << "  PASS: rate limit and credentials store" << std::endl;
}

void test_offline_local_repo_database_checkout_resolver() {
    yv::fs_util::TempDir tmp("yv-git-test-");
    fs::path origin_dir = tmp.path() / "origin";
    fs::path cache_dir = tmp.path() / "cache";

    create_local_git_repo(origin_dir);

    // 1. Legacy current_revision / fetch / clone на локальном репозитории.
    auto rev_opt = current_revision(origin_dir);
    assert(rev_opt.has_value());
    GitOid head_oid = GitOid::parse(*rev_opt);
    assert(head_oid.is_sha1());

    GitRepository local_repo = GitRepository::open(origin_dir);
    assert(local_repo.rev_parse("HEAD").value() == head_oid);
    assert(local_repo.resolve(GitReference::Branch("main")) == head_oid);
    assert(local_repo.resolve(GitReference::DefaultBranch()) == head_oid);

    GitOid feature_oid = local_repo.resolve(GitReference::Branch("feature"));
    assert(feature_oid != head_oid);
    GitOid tag_oid = local_repo.resolve(GitReference::Tag("v1.0"));
    assert(tag_oid == feature_oid);

    // Невалидная ссылка должна выбрасывать GitError.
    bool threw_invalid_ref = false;
    try {
        (void)local_repo.resolve(GitReference::Branch("nonexistent-branch"));
    } catch (const GitError& err) {
        threw_invalid_ref = true;
        assert(err.kind() == GitErrorKind::CommandFailed);
    }
    assert(threw_invalid_ref);

    // 2. Удалённый URL file:// на локальный origin.
        yv::DisplaySafeUrl repo_url =     yv::DisplaySafeUrl::from_file_path(origin_dir).value();
    GitRemote remote(repo_url);

    fs::path db_path = cache_dir / "db" / "origin-db";
    auto [db, resolved_rev] = remote.checkout(
        db_path, std::nullopt, GitReference::DefaultBranch(), std::nullopt, GitHttpSettings{}, false);
    assert(resolved_rev == head_oid);
    assert(db.contains(head_oid));
    assert(!db.contains(GitOid::parse("0000000000000000000000000000000000000000")));

    std::string short_id = db.to_short_id(head_oid);
    assert(!short_id.empty());
    assert(head_oid.as_str().rfind(short_id, 0) == 0);

    // 3. GitCheckout: клонирование и проверка свежести (.ok маркер).
    fs::path checkout_path = cache_dir / "checkouts" / short_id;
    GitCheckout checkout = db.copy_to(head_oid, checkout_path);
    assert(checkout.is_fresh());
    assert(fs::exists(checkout_path / "hello.txt"));
    assert(fs::exists(checkout_path / "second.txt"));
    fs::path ok_marker = checkout_path;
    ok_marker.replace_extension("ok");
    assert(fs::exists(ok_marker));

    // Повторный copy_to переиспользует свежий checkout.
    GitCheckout checkout2 = db.copy_to(head_oid, checkout_path);
    assert(checkout2.is_fresh());

    // 4. GitSource::fetch со ссылкой на тег @v1.0.
    std::string file_url_str = "file://" + origin_dir.string() + "@v1.0";
    auto parsed_git_url = GitUrl::parse(file_url_str);
    assert(std::holds_alternative<GitUrl>(parsed_git_url));
    GitUrl tag_git_url = std::get<GitUrl>(std::move(parsed_git_url));

    GitSource source(tag_git_url, cache_dir, GitHttpSettings{});
    Fetch fetched = source.fetch();
    assert(fetched.git().precise().has_value());
    assert(*fetched.git().precise() == feature_oid);
    assert(fs::exists(fetched.path() / "feature.txt"));
    // LFS не включён — check_lfs не бросает исключение.
    fetched.check_lfs();

    // 5. GitResolver: fetch и дедупликация.
    GitResolver resolver;
    assert(!resolver.get_precise(tag_git_url).has_value());
    Fetch resolver_fetch = resolver.fetch(tag_git_url, GitHttpSettings{}, cache_dir);
    assert(resolver_fetch.git().precise().has_value());
    assert(*resolver_fetch.git().precise() == feature_oid);
    assert(resolver.get_precise(tag_git_url).has_value());
    assert(*resolver.get_precise(tag_git_url) == feature_oid);

    auto precise_url = resolver.precise(tag_git_url);
    assert(precise_url.has_value());
    assert(precise_url->precise() == feature_oid);

    // same_ref: ссылка на тег v1.0 и точный коммит feature_oid — один и тот же коммит.
    GitUrl exact_feature_url = std::get<GitUrl>(
        GitUrl::parse("file://" + origin_dir.string() + "@" + feature_oid.as_str()));
    assert(resolver.same_ref(tag_git_url, exact_feature_url));
    // Ссылка на main и feature — разные коммиты.
    GitUrl main_url = std::get<GitUrl>(GitUrl::parse("file://" + origin_dir.string() + "@main"));
    assert(!resolver.same_ref(main_url, tag_git_url));

    // 6. GitHub fast path с мок-фетчером (оффлайн).
    GitUrl gh_url = GitUrl::parse_or_throw("https://github.com/astral-sh/uv.git@main");
    GitResolver fast_resolver;
    const std::string fake_sha = "1111111111111111111111111111111111111111";
    auto fast_oid = fast_resolver.github_fast_path(
        gh_url,
        [&](const std::string& api_url,
            const std::vector<std::pair<std::string, std::string>>& headers) {
            assert(api_url == "https://api.github.com/repos/astral-sh/uv/commits/main");
            bool has_accept = false;
            for (const auto& [k, v] : headers) {
                if (k == "Accept" && v == "application/vnd.github.3.sha") has_accept = true;
            }
            assert(has_accept);
            return std::make_pair(200, fake_sha + "\n");
        });
    assert(fast_oid.has_value());
    assert(fast_oid->as_str() == fake_sha);
    assert(fast_resolver.get_precise(gh_url) == GitOid::parse(fake_sha));

    // 403 включает глобальный rate-limit, повторный запрос не выполняется.
    github_rate_limit_status().reset();
    GitUrl gh_other = GitUrl::parse_or_throw("https://github.com/astral-sh/other-repo.git@main");
    auto none_403 = fast_resolver.github_fast_path(
        gh_other,
        [](const std::string&, const std::vector<std::pair<std::string, std::string>>&) {
            return std::make_pair(403, "");
        });
    assert(!none_403.has_value());
    assert(github_rate_limit_status().is_active());

    bool called_after_limit = false;
    GitUrl gh_third = GitUrl::parse_or_throw("https://github.com/astral-sh/third-repo.git@main");
    auto none_skipped = fast_resolver.github_fast_path(
        gh_third,
        [&](const std::string&, const std::vector<std::pair<std::string, std::string>>&) {
            called_after_limit = true;
            return std::make_pair(200, "2222222222222222222222222222222222222222");
        });
    assert(!none_skipped.has_value());
    assert(!called_after_limit);
    github_rate_limit_status().reset();
    std::cout << "  PASS: offline local repo database, checkout, source, resolver" << std::endl;
}

} // namespace

int main() {
    std::cout << "=== Git Test Suite ===" << std::endl;
    test_parse_git_url_simple();
    test_parse_git_url_with_ref();
    test_git_plus_prefix();
    test_to_string();
    test_git_env_and_submodule_config();
    test_rate_limit_and_credentials();
    test_offline_local_repo_database_checkout_resolver();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
