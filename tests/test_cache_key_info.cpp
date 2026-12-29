#include "yv/cache_info.hpp"
#include "yv/cache_key.hpp"
#include "yv/redacted.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

#define CHECK(expr)                                                                      \
    do {                                                                                 \
        if (!(expr)) {                                                                   \
            std::cerr << "FAIL: " << #expr << " at " << __FILE__ << ":" << __LINE__     \
                      << std::endl;                                                      \
            std::exit(1);                                                                \
        }                                                                                \
    } while (0)

#define CHECK_EQ(a, b)                                                                   \
    do {                                                                                 \
        auto _a = (a);                                                                   \
        auto _b = (b);                                                                   \
        if (!(_a == _b)) {                                                               \
            std::cerr << "FAIL: " << #a << " == " << #b << " at " << __FILE__ << ":"     \
                      << __LINE__ << "\n  lhs: [" << _a << "]\n  rhs: [" << _b << "]"   \
                      << std::endl;                                                      \
            std::exit(1);                                                                \
        }                                                                                \
    } while (0)

static fs::path make_temp_dir(const std::string& suffix) {
    auto p = fs::temp_directory_path() / ("yv_test_ck_" + suffix + "_" + std::to_string(::getpid()));
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p);
    return p;
}

// ============================================================================
// 1. CacheKeyHasher & SeaHash 4.1.0 parity
// ============================================================================

static void test_cache_key_hasher() {
    using namespace yv::cache_key;

    // Exact upstream test vector from uv-cache-key/src/digest.rs:
    // SafeUrl::parse_relaxed("https://user:password@example.com/script.py?sig=signature")
    // -> expected cache_digest == "a9cdc0a52c71246a"
    {
        auto url = yv::DisplaySafeUrl::parse_relaxed(
            "https://user:password@example.com/script.py?sig=signature");
        CHECK_EQ(cache_digest(url), "a9cdc0a52c71246a");
    }

    // Streaming vs single-call equivalence (32-byte buffer boundary crossing)
    {
        std::string data(75, 'z');
        CacheKeyHasher h1;
        h1.write_str(data);
        uint64_t d1 = h1.finish();

        CacheKeyHasher h2;
        for (char c : data) {
            h2.write_u8(static_cast<uint8_t>(c));
        }
        h2.write_u8(0xff);
        uint64_t d2 = h2.finish();
        CHECK_EQ(d1, d2);
    }

    // Determinism across repeated invocations
    {
        CacheKeyHasher a, b;
        a.write_u64(42);
        a.write_str("hello");
        b.write_u64(42);
        b.write_str("hello");
        CHECK_EQ(a.finish(), b.finish());
        CHECK_EQ(u64_to_le_hex(a.finish()).size(), 16u);
    }

    // cache_name normalization (uv-cache-key/src/digest.rs tests)
    {
        CHECK_EQ(cache_name("foo"), "foo");
        CHECK_EQ(cache_name("foo-bar"), "foo-bar");
        CHECK_EQ(cache_name("foo_bar"), "foo-bar");
        CHECK_EQ(cache_name("foo-bar_baz"), "foo-bar-baz");
        CHECK_EQ(cache_name("foo-bar_baz_"), "foo-bar-baz");
        CHECK_EQ(cache_name("foo-_bar_baz"), "foo-bar-baz");
        CHECK(cache_name("_+-_").has_value() == false);

        std::string long_a(300, 'a');
        CHECK_EQ(cache_name(long_a, 100)->size(), 100u);
        std::string long_hex;
        for (int i = 0; i < 50; ++i) long_hex += "abcdef";
        CHECK_EQ(cache_name(long_hex, 100)->size(), 100u);
        CHECK_EQ(cache_name("aaaa_bbbb", 5).value_or(""), "aaaa");
    }
    std::cout << "  PASS: CacheKeyHasher" << std::endl;
}

// ============================================================================
// 2. CanonicalUrl & GitUpstreamUrl & RepositoryUrl
// ============================================================================

static void test_canonical_url() {
    using namespace yv::cache_key;

    // Credentials do not affect cache key
    {
        auto h_of = [](const std::string& s) {
            CacheKeyHasher h;
            CanonicalUrl::from_url(yv::DisplaySafeUrl::parse(s)).cache_key(h);
            return h.finish();
        };
        uint64_t base = h_of("https://example.com/pypa/sample-namespace-packages.git@2.0.0");
        CHECK_EQ(base, h_of("https://user:foo@example.com/pypa/sample-namespace-packages.git@2.0.0"));
        CHECK_EQ(base, h_of("https://user:bar@example.com/pypa/sample-namespace-packages.git@2.0.0"));
        CHECK_EQ(base, h_of("https://:bar@example.com/pypa/sample-namespace-packages.git@2.0.0"));
        CHECK_EQ(base, h_of("https://user:@example.com/pypa/sample-namespace-packages.git@2.0.0"));
    }

    // Git source `.git` normalization and fragment/revision preservation
    {
        auto canon = [](const std::string& s) {
            return CanonicalUrl::from_url(yv::DisplaySafeUrl::parse(s));
        };
        CHECK_EQ(canon("git+https://github.com/pypa/sample-namespace-packages.git"),
                 canon("git+https://github.com/pypa/sample-namespace-packages"));
        CHECK_EQ(canon("git+https://github.com/pypa/sample-namespace-packages.git@2.0.0"),
                 canon("git+https://github.com/pypa/sample-namespace-packages@2.0.0"));
        CHECK(canon("git+https://github.com/pypa/sample-namespace-packages.git") !=
              canon("git+https://github.com/pypa/sample-packages.git"));
        CHECK(canon("git+https://github.com/pypa/sample-namespace-packages.git#subdirectory=pkg_resources/pkg_a") !=
              canon("git+https://github.com/pypa/sample-namespace-packages.git#subdirectory=pkg_resources/pkg_b"));
        CHECK(canon("git+https://github.com/pypa/sample-namespace-packages.git") !=
              canon("git+https://github.com/pypa/sample-namespace-packages.git#lfs=true"));
    }

    // HTTP vs file URL canonicalization rules
    {
        auto canon = [](const std::string& s) {
            return CanonicalUrl::from_url(yv::DisplaySafeUrl::parse(s));
        };
        // Trailing slash stripped
        CHECK_EQ(canon("https://example.com/simple/"), canon("https://example.com/simple"));
        CHECK(canon("https://example.com/simple/") != canon("https://example.com/simple.git/"));

        // HTTP preserves percent-encoding
        CHECK(canon("https://github.com/pypa/sample%2Fnamespace%2Fpackages") !=
              canon("https://github.com/pypa/sample/namespace/packages"));
        CHECK(canon("https://github.com/pypa/sample%2Bnamespace%2Bpackages") !=
              canon("https://github.com/pypa/sample+namespace+packages"));
        CHECK(canon("https://github.com/pypa/%C3%89xample") !=
              canon("https://github.com/pypa/Éxample"));
        CHECK(canon("https://github.com/pypa/Éxample") !=
              canon("https://github.com/pypa/éxample"));

        // File URLs decode percent-encoding per segment (but %2F stays in one segment)
        CHECK(canon("file:///home/ferris/my_project%2Fmy_project-0.1.0-py3-none-any.whl") !=
              canon("file:///home/ferris/my_project/my_project-0.1.0-py3-none-any.whl"));
        CHECK_EQ(canon("file:///home/ferris/my_project/my_project-0.1.0%2Bfoo-py3-none-any.whl"),
                 canon("file:///home/ferris/my_project/my_project-0.1.0+foo-py3-none-any.whl"));
    }

    // GitUpstreamUrl
    {
        auto up1 = GitUpstreamUrl::parse("https://github.com/PYPA/sample-namespace-packages.git");
        auto up2 = GitUpstreamUrl::parse("https://github.com/pypa/sample-namespace-packages");
        CHECK_EQ(up1, up2);
        CHECK(up1 != GitUpstreamUrl::parse("https://github.com/pypa/sample-packages.git"));
        CHECK_EQ(up1, GitUpstreamUrl::parse(
            "https://user:password@github.com/pypa/sample-namespace-packages.git?query=value#fragment"));
        CHECK(up1.checkout_digest(false) != up1.checkout_digest(true));

        // Preserves @ in transport paths when not a .git suffix match
        auto plain = GitUpstreamUrl::parse("https://example.com/pkg@tenant");
        auto suffixed = GitUpstreamUrl::parse("https://example.com/pkg.git@tenant");
        CHECK(plain != suffixed);
        CHECK_EQ(suffixed, GitUpstreamUrl::parse("https://example.com/pkg.git%40tenant"));
    }

    // RepositoryUrl
    {
        RepositoryUrl r1("git+https://github.com/org/repo.git@v1.0#subdirectory=src");
        CHECK_EQ(r1.str(), "https://github.com/org/repo.git");
        RepositoryUrl r2("https://github.com/org/repo.git/");
        CHECK_EQ(r2.str(), "https://github.com/org/repo.git");
    }
    std::cout << "  PASS: CanonicalUrl" << std::endl;
}

// ============================================================================
// 3. Glob splitting & clustering tests (uv-cache-info/src/glob.rs)
// ============================================================================

static void test_globs() {
    using namespace yv::cache_info;

    auto check_split = [](const std::string& input, const std::string& base, const std::string& pat) {
        auto res = split_glob(input);
        CHECK_EQ(res.base.string(), base);
        CHECK_EQ(res.pattern.string(), pat);
    };
    check_split("", "", "");
    check_split("a", "", "a");
    check_split("a/b", "a", "b");
    check_split("a/b/", "a", "b");
    check_split("a/.//b/", "a", "b");
    check_split("./a/b/c", "a/b", "c");
    check_split("c/d/*", "c/d", "*");
    check_split("c/d/*/../*", "c/d", "*/../*");
    check_split("a/?b/c", "a", "?b/c");
    check_split("/a/b/*", "/a/b", "*");
    check_split("../x/*", "../x", "*");
    check_split("a/{b,c}/d", "a", "{b,c}/d");
    check_split("a/[bc]/d", "a", "[bc]/d");
    check_split("*", "", "*");
    check_split("*/*", "", "*/*");
    check_split("..", "..", "");
    check_split("/", "/", "");

    // Clustering checks
    auto norm_cluster = [](std::vector<std::string> patterns) {
        auto res = cluster_globs(patterns);
        std::vector<std::pair<std::string, std::vector<std::string>>> out;
        for (auto& [base, pats] : res) {
            std::sort(pats.begin(), pats.end());
            out.emplace_back(base.string(), std::move(pats));
        }
        std::sort(out.begin(), out.end());
        return out;
    };
    using Groups = std::vector<std::pair<std::string, std::vector<std::string>>>;

    CHECK((norm_cluster({"a/b/*", "a/c/*"}) == Groups{{"a/b", {"*"}}, {"a/c", {"*"}}}));
    CHECK((norm_cluster({"./a/b/*", "a/c/*"}) == Groups{{"a/b", {"*"}}, {"a/c", {"*"}}}));
    CHECK((norm_cluster({"x/*", "y/*"}) == Groups{{"x", {"*"}}, {"y", {"*"}}}));
    CHECK((norm_cluster({}) == Groups{}));
    CHECK((norm_cluster({"./*", "a/*", "../foo/*.png"}) ==
           Groups{{"", {"*", "a/*"}}, {"../foo", {"*.png"}}}));
    CHECK((norm_cluster({"file1.txt", "file2.txt"}) ==
           Groups{{"", {"file1.txt", "file2.txt"}}}));
    CHECK((norm_cluster({"a/file1.txt", "a/file2.txt"}) ==
           Groups{{"a", {"file1.txt", "file2.txt"}}}));
    CHECK((norm_cluster({"a/{b,c}/*", "a/d?/*"}) ==
           Groups{{"a", {"{b,c}/*", "d?/*"}}}));
    std::cout << "  PASS: Glob splitting & clustering" << std::endl;
}

// ============================================================================
// 4. Timestamp & CacheInfo tests
// ============================================================================

static void test_timestamp_and_cache_info() {
    using namespace yv::cache_info;

    // Timestamp nanosecond precision & RFC3339 round-trip
    {
        Timestamp ts = Timestamp::from_unix_nanos(1700000000, 123456789);
        CHECK_EQ(ts.unix_seconds(), 1700000000LL);
        CHECK_EQ(ts.unix_nanoseconds_part(), 123456789LL);
        auto rfc = ts.to_rfc3339();
        CHECK_EQ(rfc, "2023-11-14T22:13:20.123456789Z");
        auto parsed = Timestamp::from_rfc3339(rfc);
        CHECK(parsed.has_value());
        CHECK(*parsed == ts);
        CHECK(parsed->unix_nanoseconds_part() == 123456789LL);

        Timestamp t1 = Timestamp::from_unix_nanos(100, 0);
        Timestamp t2 = Timestamp::from_unix_nanos(100, 1);
        CHECK(t1 < t2);
        CHECK(t2 > t1);
    }

    // CacheInfo::from_file & staleness detection
    {
        auto dir = make_temp_dir("file_stale");
        auto f = dir / "setup.py";
        {
            std::ofstream out(f);
            out << "print('v1')\n";
        }
        CacheInfo cached = CacheInfo::from_file(f);
        CHECK(cached.timestamp().has_value());
        CHECK(!cached.is_empty());

        // Immediately after creation, not stale
        auto res1 = compute_staleness(f, {cached});
        CHECK(!res1.stale);

        // Modify file (advance ctime/mtime by rewriting after sleep or utimensat)
        struct timespec times[2];
        times[0].tv_sec = cached.timestamp()->unix_seconds() + 10;
        times[0].tv_nsec = 500000000;
        times[1] = times[0];
        ::utimensat(AT_FDCWD, f.c_str(), times, 0);
        // Note: Timestamp uses ctime on Unix, which utimensat also updates.
        // Trigger chmod to ensure ctime advances reliably.
        ::chmod(f.c_str(), 0644);

        auto res2 = compute_staleness(f, {cached});
        CHECK(res2.stale);

        // Missing cached -> always stale
        auto res3 = compute_staleness(f, CacheInfoConfig{});
        CHECK(res3.stale);

        fs::remove_all(dir);
    }

    // CacheInfo::from_directory with pyproject.toml cache-keys, env, dirs
    {
        auto dir = make_temp_dir("dir_info");
        {
            std::ofstream py(dir / "pyproject.toml");
            py << R"(
[tool.uv]
cache-keys = [
    "Cargo.lock",
    { file = "**/*.py" },
    { dir = "src" },
    { env = "YV_TEST_CACHE_VAR" },
]
)";
        }
        fs::create_directories(dir / "src" / "pkg");
        {
            std::ofstream lock(dir / "Cargo.lock");
            lock << "[package]\nname = \"demo\"\n";
            std::ofstream pyfile(dir / "src" / "pkg" / "mod.py");
            pyfile << "x = 1\n";
        }
        ::setenv("YV_TEST_CACHE_VAR", "v1", 1);

        CacheInfo info = CacheInfo::from_directory(dir);
        CHECK(info.timestamp().has_value());
        CHECK_EQ(info.env().at("YV_TEST_CACHE_VAR").value_or(""), "v1");
        CHECK_EQ(info.directories().size(), 1u);
        CHECK(info.directories().at("src").has_value());

        // Changing env invalidates CacheInfo
        ::setenv("YV_TEST_CACHE_VAR", "v2", 1);
        CacheInfo current = CacheInfo::from_directory(dir);
        CHECK(info.is_stale_compared_to(current));

        // JSON round-trip
        auto j = info.to_json();
        auto restored = CacheInfo::from_json(j);
        CHECK(restored == info);

        // TOML serialization includes expected keys
        std::string toml_str = info.to_toml();
        CHECK(toml_str.find("timestamp = ") != std::string::npos);
        CHECK(toml_str.find("YV_TEST_CACHE_VAR") != std::string::npos);

        ::unsetenv("YV_TEST_CACHE_VAR");
        fs::remove_all(dir);
    }

    // parse_cache_keys_from_toml error cases (extra fields, empty table)
    {
        bool threw_extra = false;
        try {
            parse_cache_keys_from_toml("[tool.uv]\ncache-keys = [{ file = \"a\", env = \"B\" }]\n");
        } catch (const CacheInfoError& e) {
            threw_extra = (e.kind() == CacheInfoError::Kind::PyprojectToml);
        }
        CHECK(threw_extra);

        bool threw_empty = false;
        try {
            parse_cache_keys_from_toml("[tool.uv]\ncache-keys = [{}]\n");
        } catch (const CacheInfoError& e) {
            threw_empty = (e.kind() == CacheInfoError::Kind::PyprojectToml);
        }
        CHECK(threw_empty);
    }

    // Git info reading from linked worktree with packed-refs (uv-cache-info/src/git_info.rs test)
    {
        const std::string COMMIT_1 = "1b6638fdb424e993d8354e75c55a3e524050c857";
        const std::string COMMIT_2 = "a1a42cbd10d83bafd8600ba81f72bbef6c579385";

        auto temp_dir = make_temp_dir("git_wt");
        auto worktree = temp_dir / "worktree";
        auto common_git_dir = temp_dir / "common.git";
        auto worktree_git_dir = common_git_dir / "worktrees" / "worktree";

        fs::create_directories(worktree);
        fs::create_directories(worktree_git_dir);

        {
            std::ofstream f(worktree / ".git");
            f << "gitdir: " << worktree_git_dir.string() << "\n";
        }
        {
            std::ofstream f(worktree_git_dir / "HEAD");
            f << "ref: refs/heads/main\n";
        }
        {
            std::ofstream f(worktree_git_dir / "commondir");
            f << "../..\n";
        }
        {
            std::ofstream f(common_git_dir / "packed-refs");
            f << "# pack-refs with: peeled fully-peeled sorted\n"
              << COMMIT_1 << " refs/heads/main\n"
              << COMMIT_2 << " refs/tags/v0.1.0\n"
              << "^" << COMMIT_1 << "\n";
        }

        auto commit = read_commit_from_repository(worktree);
        CHECK(commit.has_value());
        CHECK_EQ(commit->hash, COMMIT_1);

        auto tags = read_tags_from_repository(worktree);
        CHECK(tags.has_value());
        CHECK_EQ(tags->size(), 1u);
        CHECK_EQ(tags->at("v0.1.0"), COMMIT_2);

        // Now add loose refs overriding packed-refs
        fs::create_directories(common_git_dir / "refs" / "heads");
        fs::create_directories(common_git_dir / "refs" / "tags");
        {
            std::ofstream f(common_git_dir / "refs" / "heads" / "main");
            f << COMMIT_2;
        }
        {
            std::ofstream f(common_git_dir / "refs" / "tags" / "v0.1.0");
            f << COMMIT_1;
        }

        auto commit2 = read_commit_from_repository(worktree);
        CHECK(commit2.has_value());
        CHECK_EQ(commit2->hash, COMMIT_2);

        auto tags2 = read_tags_from_repository(worktree);
        CHECK(tags2.has_value());
        CHECK_EQ(tags2->at("v0.1.0"), COMMIT_1);

        fs::remove_all(temp_dir);
    }
    std::cout << "  PASS: Timestamp & CacheInfo" << std::endl;
}

int main() {
    std::cout << "=== CacheKey & CacheInfo Tests ===" << std::endl;
    test_cache_key_hasher();
    test_canonical_url();
    test_globs();
    test_timestamp_and_cache_info();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
