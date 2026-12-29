#include "yv/auth.hpp"
#include "yv/git_types.hpp"
#include "yv/keyring.hpp"
#include "yv/netrc.hpp"
#include "yv/redacted.hpp"
#include "yv/sigstore.hpp"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/ec.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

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
                      << __LINE__ << std::endl;                                          \
            std::exit(1);                                                                \
        }                                                                                \
    } while (0)

static fs::path make_temp_dir(const std::string& suffix) {
    auto p = fs::temp_directory_path() / ("yv_test_" + suffix + "_" + std::to_string(::getpid()));
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p);
    return p;
}

// ============================================================================
// 1. DisplaySafeUrl tests (uv-redacted parity)
// ============================================================================

static void test_display_safe_url() {
    // Basic parse & redaction
    {
        auto u = yv::DisplaySafeUrl::parse("https://user:pass@pypi-proxy.fly.dev/basic-auth/simple");
        CHECK_EQ(u.scheme(), "https");
        CHECK_EQ(*u.host_str(), "pypi-proxy.fly.dev");
        CHECK_EQ(*u.username(), "user");
        CHECK_EQ(*u.password(), "pass");
        CHECK(u.has_credentials());
        CHECK_EQ(u.to_raw_string(), "https://user:pass@pypi-proxy.fly.dev/basic-auth/simple");
        CHECK_EQ(u.to_redacted_string(), "https://user:****@pypi-proxy.fly.dev/basic-auth/simple");
    }
    // Just password
    {
        auto u = yv::DisplaySafeUrl::parse("https://:pass@pypi-proxy.fly.dev/basic-auth/simple");
        CHECK_EQ(*u.username(), "");
        CHECK_EQ(*u.password(), "pass");
        CHECK_EQ(u.to_redacted_string(), "https://:****@pypi-proxy.fly.dev/basic-auth/simple");
    }
    // Just username (redacted as ****@)
    {
        auto u = yv::DisplaySafeUrl::parse("https://user@pypi-proxy.fly.dev/basic-auth/simple");
        CHECK(u.password().has_value() == false);
        CHECK_EQ(u.to_redacted_string(), "https://****@pypi-proxy.fly.dev/basic-auth/simple");
    }
    // SSH git username preserved
    {
        auto u = yv::DisplaySafeUrl::parse("ssh://git@github.com/org/repo");
        CHECK_EQ(*u.username(), "git");
        CHECK(u.password().has_value() == false);
        CHECK_EQ(u.to_redacted_string(), "ssh://git@github.com/org/repo");
        auto u2 = yv::DisplaySafeUrl::parse("git+ssh://git@github.com/org/repo");
        CHECK_EQ(u2.to_redacted_string(), "git+ssh://git@github.com/org/repo");
    }
    // Default port normalization
    {
        auto u = yv::DisplaySafeUrl::parse("https://example.com:443/path");
        CHECK(u.port().has_value() == false);
        CHECK_EQ(*u.port_or_known_default(), 443);
        auto u2 = yv::DisplaySafeUrl::parse("http://example.com:80/path");
        CHECK(u2.port().has_value() == false);
        CHECK_EQ(*u2.port_or_known_default(), 80);
        auto u3 = yv::DisplaySafeUrl::parse("https://example.com:80/path");
        CHECK(u3.port().has_value() == true);
        CHECK_EQ(*u3.port(), 80);
        auto u4 = yv::DisplaySafeUrl::parse("https://example.com:8443/path");
        CHECK_EQ(*u4.port(), 8443);
    }
    // IPv4 & IPv6 hosts
    {
        auto u4 = yv::DisplaySafeUrl::parse("http://127.0.0.1:8080/simple/");
        CHECK_EQ(*u4.host_str(), "127.0.0.1");
        CHECK_EQ(*u4.port(), 8080);
        auto u6 = yv::DisplaySafeUrl::parse("http://[::1]:8080/simple/");
        CHECK_EQ(*u6.host_str(), "[::1]");
        CHECK_EQ(*u6.port(), 8080);
    }
    // Ambiguous authority rejection
    {
        bool threw = false;
        try {
            yv::DisplaySafeUrl::parse("https://user/name:password@example.com/project");
        } catch (const yv::DisplaySafeUrlError& e) {
            threw = true;
            CHECK(e.kind() == yv::DisplaySafeUrlErrorKind::AmbiguousAuthority);
            CHECK_EQ(std::string(e.what()),
                     "ambiguous user/pass authority in URL (not percent-encoded?): https:***@example.com/project");
        }
        CHECK(threw);
    }
    // Non-ambiguous nested git+https proxy URLs
    {
        auto u = yv::DisplaySafeUrl::parse("git+https://githubproxy.cc/https://github.com/user/repo.git@branch");
        CHECK_EQ(u.scheme(), "git+https");
    }
    // file:// URLs not ambiguous + Windows drive letter
    {
        auto u = yv::DisplaySafeUrl::parse("file:///C:/jenkins/python_Manager@2/venv%201/workspace");
        CHECK_EQ(u.scheme(), "file");
        CHECK(u.is_file());
    }
    // Sensitive query parameters redaction (AWS, Azure, CloudFront, GCS, percent-encoded keys)
    {
        auto u = yv::DisplaySafeUrl::parse(
            "https://bucket.s3.amazonaws.com/dist.whl?X-Amz%2DSignature=signature&X-Amz-Credential=credential&X-Amz-Security-Token=token&safe=value");
        CHECK_EQ(u.to_redacted_string(),
                 "https://bucket.s3.amazonaws.com/dist.whl?X-Amz-Signature=****&X-Amz-Credential=****&X-Amz-Security-Token=****&safe=value");
        auto u2 = yv::DisplaySafeUrl::parse(
            "https://example.blob.core.windows.net/dist.whl?sv=2026-01-01&sig=signature&sp=r");
        CHECK_EQ(u2.to_redacted_string(),
                 "https://example.blob.core.windows.net/dist.whl?sv=2026-01-01&sig=****&sp=r");
        auto u3 = yv::DisplaySafeUrl::parse(
            "https://example.cloudfront.net/dist.whl?Expires=1767290400&Signature=signature&Key-Pair-Id=key");
        CHECK_EQ(u3.to_redacted_string(),
                 "https://example.cloudfront.net/dist.whl?Expires=1767290400&Signature=****&Key-Pair-Id=key");
        auto u4 = yv::DisplaySafeUrl::parse(
            "https://storage.googleapis.com/bucket/dist.whl?X-Goog-Credential=credential&X-Goog-Expires=900&X-Goog-Signature=signature");
        CHECK_EQ(u4.to_redacted_string(),
                 "https://storage.googleapis.com/bucket/dist.whl?X-Goog-Credential=****&X-Goog-Expires=900&X-Goog-Signature=****");
    }
    // redact_in message
    {
        auto u = yv::DisplaySafeUrl::parse("https://user:pass@example.com/org/repo.git");
        std::string msg = "failed to fetch '" + u.to_raw_string() + "'";
        CHECK_EQ(u.redact_in(msg), "failed to fetch 'https://user:****@example.com/org/repo.git'");
    }
    // remove_credentials & without_credentials
    {
        auto u = yv::DisplaySafeUrl::parse("https://user:pass@pypi-proxy.fly.dev/basic-auth/simple");
        auto clean = u.without_credentials();
        CHECK(clean.username().has_value() == false);
        CHECK(clean.password().has_value() == false);
        CHECK_EQ(clean.to_raw_string(), "https://pypi-proxy.fly.dev/basic-auth/simple");
        // Preserve ssh git username
        auto ssh = yv::DisplaySafeUrl::parse("ssh://git@github.com/org/repo");
        auto ssh_clean = ssh.without_credentials();
        CHECK_EQ(*ssh_clean.username(), "git");
    }
    // join
    {
        auto base = yv::DisplaySafeUrl::parse("https://token@example.com/abc/");
        auto joined = base.join("foo");
        CHECK_EQ(joined.to_raw_string(), "https://token@example.com/abc/foo");
        CHECK_EQ(joined.to_redacted_string(), "https://****@example.com/abc/foo");
        auto joined2 = base.join("../bar?x=1#frag");
        CHECK_EQ(joined2.path(), "/bar");
        CHECK_EQ(*joined2.query(), "x=1");
        CHECK_EQ(*joined2.fragment(), "frag");
        auto joined3 = base.join("https://other.example/x");
        CHECK_EQ(joined3.to_raw_string(), "https://other.example/x");
    }
    // path_segments, query_pairs, setters
    {
        auto u = yv::DisplaySafeUrl::parse("https://example.com/a/b/c?x=1+2&y=foo%20bar#frag");
        auto segs = u.path_segments();
        CHECK(segs.has_value());
        CHECK_EQ(segs->size(), 3u);
        CHECK_EQ((*segs)[0], "a");
        CHECK_EQ((*segs)[1], "b");
        CHECK_EQ((*segs)[2], "c");
        auto qp = u.query_pairs();
        CHECK_EQ(qp.size(), 2u);
        CHECK_EQ(qp[0].first, "x");
        CHECK_EQ(qp[0].second, "1 2");
        CHECK_EQ(qp[1].first, "y");
        CHECK_EQ(qp[1].second, "foo bar");

        CHECK(u.set_username("user@domain"));
        CHECK(u.set_password("pass=="));
        CHECK_EQ(u.to_redacted_string(), "https://user%40domain:****@example.com/a/b/c?x=1+2&y=foo%20bar#frag");
    }
    // File path conversions
    {
        fs::path p("/tmp/my dir/file.txt");
        auto fu = yv::DisplaySafeUrl::from_file_path(p);
        CHECK(fu.has_value());
        CHECK(fu->is_file());
        CHECK_EQ(fu->to_raw_string(), "file:///tmp/my%20dir/file.txt");
        auto back = fu->to_file_path();
        CHECK(back.has_value());
        CHECK_EQ(back->string(), p.string());

        fs::path dp("/tmp/my dir/");
        auto du = yv::DisplaySafeUrl::from_directory_path(dp);
        CHECK(du.has_value());
        CHECK(du->to_raw_string().ends_with('/'));
    }
    // Opaque URL (mailto)
    {
        auto u = yv::DisplaySafeUrl::parse("mailto:ferris@example.com?X-Amz-Signature=signature");
        CHECK(u.cannot_be_a_base());
        CHECK(u.path_segments().has_value() == false);
        CHECK_EQ(u.to_redacted_string(), "mailto:ferris@example.com?X-Amz-Signature=****");
    }
    // hash & ordering
    {
        auto u1 = yv::DisplaySafeUrl::parse("https://EXAMPLE.COM/simple/");
        auto u2 = yv::DisplaySafeUrl::parse("https://example.com/simple/");
        CHECK(u1.to_raw_string() == u2.to_raw_string());
        std::hash<yv::DisplaySafeUrl> h;
        CHECK_EQ(h(u1), h(u2));
    }
    std::cout << "  PASS: DisplaySafeUrl" << std::endl;
}

// ============================================================================
// 2. Netrc tests (uv-netrc parity)
// ============================================================================

static void test_netrc() {
    // Top-level unordered tokens + default
    {
        auto nrc = yv::netrc::Netrc::parse(
            "machine host.domain.com password pass1 login log1 account acct1\n"
            "default login log2 password pass2 account acct2\n");
        CHECK_EQ(nrc.hosts.at("host.domain.com").login, "log1");
        CHECK_EQ(nrc.hosts.at("host.domain.com").account, "acct1");
        CHECK_EQ(nrc.hosts.at("host.domain.com").password, "pass1");
        CHECK_EQ(nrc.hosts.at("default").login, "log2");
        auto* def = nrc.find_or_default("unknown.example.com");
        CHECK(def != nullptr);
        CHECK_EQ(def->password, "pass2");
    }
    // Macros
    {
        auto nrc = yv::netrc::Netrc::parse(
            "macdef macro1\nline1\nline2\n\nmacdef macro2\nline3\nline4\n");
        CHECK_EQ(nrc.macros.at("macro1").size(), 2u);
        CHECK_EQ(nrc.macros.at("macro1")[0], "line1");
        CHECK_EQ(nrc.macros.at("macro2")[1], "line4");
    }
    // Optional tokens
    {
        for (const char* item : {
                 "machine host.domain.com",
                 "machine host.domain.com login",
                 "machine host.domain.com account",
                 "machine host.domain.com password",
                 "machine host.domain.com login \"\" account",
             }) {
            auto nrc = yv::netrc::Netrc::parse(item);
            CHECK_EQ(nrc.hosts.at("host.domain.com").login, "");
            CHECK_EQ(nrc.hosts.at("host.domain.com").password, "");
        }
    }
    // Quoted values, escapes, hashes in values
    {
        auto nrc = yv::netrc::Netrc::parse(
            "machine host.domain.com login \"lo g\" password \"pa#ss\" account #acct\n");
        CHECK_EQ(nrc.hosts.at("host.domain.com").login, "lo g");
        CHECK_EQ(nrc.hosts.at("host.domain.com").password, "pa#ss");
        CHECK_EQ(nrc.hosts.at("host.domain.com").account, "#acct");
    }
    // Comments & line numbers
    {
        bool threw = false;
        try {
            yv::netrc::Netrc::parse("# comment\n# comment2\nbad_token foo\n");
        } catch (const yv::netrc::ParsingError& e) {
            threw = true;
            CHECK_EQ(e.lineno(), 3u);
            CHECK_EQ(std::string(e.what()), "parsing error: bad toplevel token 'bad_token' (line 3)");
        }
        CHECK(threw);
    }
    // Invalid follower token
    {
        bool threw = false;
        try {
            yv::netrc::Netrc::parse("machine host.domain.com invalid\n");
        } catch (const yv::netrc::ParsingError& e) {
            threw = true;
            CHECK_EQ(std::string(e.what()), "parsing error: bad follower token 'invalid' (line 1)");
        }
        CHECK(threw);
    }
    // File & NETRC env
    {
        auto dir = make_temp_dir("netrc");
        auto file = dir / "custom.netrc";
        {
            std::ofstream f(file);
            f << "machine cocolog-nifty.com\nlogin jmarten0\npassword cC2&yt7ZX\n";
        }
        ::setenv("NETRC", file.c_str(), 1);
        auto nrc = yv::netrc::Netrc::from_env();
        auto* auth = nrc.find("cocolog-nifty.com");
        CHECK(auth != nullptr);
        CHECK_EQ(auth->login, "jmarten0");
        CHECK_EQ(auth->password, "cC2&yt7ZX");
        ::unsetenv("NETRC");
        fs::remove_all(dir);
    }
    std::cout << "  PASS: Netrc" << std::endl;
}

// ============================================================================
// 3. Keyring tests (uv-keyring parity)
// ============================================================================

static void test_keyring() {
    using namespace yv::keyring;

    // decode_password valid/invalid UTF-8
    {
        std::string valid = "このきれいな花は桜です";
        std::vector<uint8_t> bytes(valid.begin(), valid.end());
        CHECK_EQ(decode_password(bytes), valid);

        bool threw = false;
        try {
            decode_password({0x80});
        } catch (const KeyringError& e) {
            threw = true;
            CHECK(e.kind() == KeyringErrorKind::BadEncoding);
            CHECK_EQ(e.raw_bytes().size(), 1u);
        }
        CHECK(threw);
    }

    // Entry round-trip (set/get/update/delete)
    {
        auto entry = Entry::create("test_service", "test_user");
        bool no_entry = false;
        try { entry.get_password(); } catch (const KeyringError& e) { no_entry = (e.kind() == KeyringErrorKind::NoEntry); }
        CHECK(no_entry);

        entry.set_password("test ascii password");
        CHECK_EQ(entry.get_password(), "test ascii password");
        entry.set_password("このきれいな花は桜です");
        CHECK_EQ(entry.get_password(), "このきれいな花は桜です");
        entry.delete_credential();

        no_entry = false;
        try { entry.get_password(); } catch (const KeyringError& e) { no_entry = (e.kind() == KeyringErrorKind::NoEntry); }
        CHECK(no_entry);
    }

    // KeyringProvider::dummy fetch precedence & fallback
    {
        auto provider = KeyringProvider::dummy({
            {"https://example.com/foo", "user", "password"},
            {"example.com", "user", "other-password"},
            {"http://127.0.0.1:8080", "httpuser", "httppass"},
        });
        auto u_foo = yv::DisplaySafeUrl::parse("https://example.com/foo");
        auto c1 = provider.fetch(u_foo, "user");
        CHECK(c1.has_value());
        CHECK_EQ(c1->password, "password");

        auto u_bar = yv::DisplaySafeUrl::parse("https://example.com/bar");
        auto c2 = provider.fetch(u_bar, "user");
        CHECK(c2.has_value());
        CHECK_EQ(c2->password, "other-password");

        // HTTP scheme fallback works, but HTTPS must not match HTTP credentials (no cross-scheme)
        auto u_http = yv::DisplaySafeUrl::parse("http://127.0.0.1:8080/basic-auth/simple/anyio/");
        auto c3 = provider.fetch(u_http, std::nullopt);
        CHECK(c3.has_value());
        CHECK_EQ(c3->username, "httpuser");
        CHECK_EQ(c3->password, "httppass");

        auto u_https = yv::DisplaySafeUrl::parse("https://127.0.0.1:8080/basic-auth/simple/anyio/");
        CHECK(provider.fetch(u_https, std::nullopt).has_value() == false);
    }

    // Disabled provider returns nullopt
    {
        auto disabled = KeyringProvider::disabled();
        auto u = yv::DisplaySafeUrl::parse("https://example.com");
        CHECK(disabled.fetch(u, "user").has_value() == false);
    }

    // Subprocess runner: safe execvp test with /bin/true, /bin/false, and nonexistent binary
    {
        auto ok = run_keyring_subprocess("/bin/true", {});
        CHECK(ok.spawned);
        CHECK(ok.success);
        CHECK_EQ(ok.exit_code, 0);

        auto fail = run_keyring_subprocess("/bin/false", {});
        CHECK(fail.spawned);
        CHECK(!fail.success);
        CHECK_EQ(fail.exit_code, 1);

        auto missing = run_keyring_subprocess("/nonexistent_yv_keyring_binary_xyz", {});
        CHECK(missing.spawned);
        CHECK(!missing.success);
    }
    std::cout << "  PASS: Keyring" << std::endl;
}

// ============================================================================
// 4. Auth tests (uv-auth parity)
// ============================================================================

static void test_auth() {
    using namespace yv::auth;

    // Credentials::from_url percent decoding & error cases
    {
        auto u = yv::DisplaySafeUrl::parse("https://example.com/simple/");
        CHECK(Credentials::from_url(u).has_value() == false);

        CHECK(u.set_username("user"));
        CHECK(u.set_password("password"));
        auto creds = Credentials::from_url(u);
        CHECK(creds.has_value());
        CHECK_EQ(std::string(*creds->username()), "user");
        CHECK_EQ(std::string(*creds->password_str()), "password");
        CHECK_EQ(*creds->to_header_value(), "Basic dXNlcjpwYXNzd29yZA==");

        // Roundtrip from header
        auto parsed = Credentials::from_header_value(*creds->to_header_value());
        CHECK(parsed.has_value());
        CHECK(*parsed == *creds);

        // Empty username with password (https://:token@example.com)
        auto u2 = yv::DisplaySafeUrl::parse("https://:token@example.com/simple/first/");
        auto c2 = Credentials::from_url(u2);
        CHECK(c2.has_value());
        CHECK(c2->username().has_value() == false);
        CHECK_EQ(std::string(*c2->password_str()), "token");
        CHECK(c2->is_authenticated());

        // Invalid UTF-8 in URL username / password
        auto u_bad_user = yv::DisplaySafeUrl::parse("https://%FF:password@example.com/simple/");
        bool threw_u = false;
        try { Credentials::from_url(u_bad_user); }
        catch (const CredentialsFromUrlError& e) {
            threw_u = true;
            CHECK_EQ(std::string(e.what()), "URL username contains invalid UTF-8");
        }
        CHECK(threw_u);

        auto u_bad_pass = yv::DisplaySafeUrl::parse("https://user:%FF@example.com/simple/");
        bool threw_p = false;
        try { Credentials::from_url(u_bad_pass); }
        catch (const CredentialsFromUrlError& e) {
            threw_p = true;
            CHECK_EQ(std::string(e.what()), "URL password contains invalid UTF-8");
        }
        CHECK(threw_p);

        // Bearer & Header credentials
        auto bearer = Credentials::bearer("mytoken");
        CHECK_EQ(*bearer.to_header_value(), "Bearer mytoken");
        std::map<std::string, std::string> hdrs;
        bearer.apply_to_headers(hdrs);
        CHECK_EQ(hdrs["Authorization"], "Bearer mytoken");

        auto custom = Credentials::header("X-Api-Key", "secret123");
        custom.apply_to_headers(hdrs);
        CHECK_EQ(hdrs["X-Api-Key"], "secret123");
        CHECK_EQ(custom.redact(), "X-Api-Key: ****");
    }

    // Env credentials
    {
        ::setenv("UV_INDEX_PYTORCH_USERNAME", "envuser", 1);
        ::setenv("UV_INDEX_PYTORCH_PASSWORD", "envpass", 1);
        auto c = Credentials::from_env("pytorch");
        CHECK(c.has_value());
        CHECK_EQ(std::string(*c->username()), "envuser");
        CHECK_EQ(std::string(*c->password_str()), "envpass");
        ::unsetenv("UV_INDEX_PYTORCH_USERNAME");
        ::unsetenv("UV_INDEX_PYTORCH_PASSWORD");
    }

    // Realm matching & is_subdomain_of (ports, schemes, subdomains)
    {
        CHECK_EQ(Realm::from_url("https://example.com:443"),
                 Realm::from_url("https://example.com"));
        CHECK_EQ(Realm::from_url("http://example.com:80"),
                 Realm::from_url("http://example.com"));
        CHECK(Realm::from_url("https://example.com") != Realm::from_url("http://example.com"));
        CHECK(Realm::from_url("https://example.com:80") != Realm::from_url("https://example.com"));
        CHECK(Realm::from_url("https://example.com:1234") != Realm::from_url("https://example.com:5678"));

        auto sub_url = yv::DisplaySafeUrl::parse("https://sub.example.com");
        auto dom_url = yv::DisplaySafeUrl::parse("https://example.com");
        auto sub = RealmRef::from_url(sub_url);
        auto dom = RealmRef::from_url(dom_url);
        CHECK(sub.is_subdomain_of(dom));
        CHECK(!dom.is_subdomain_of(sub));
        CHECK(!dom.is_subdomain_of(dom));
        auto notsub_url = yv::DisplaySafeUrl::parse("https://notexample.com");
        auto notsub = RealmRef::from_url(notsub_url);
        CHECK(!notsub.is_subdomain_of(dom));
        auto deep_url = yv::DisplaySafeUrl::parse("https://foo.bar.example.com");
        auto deep = RealmRef::from_url(deep_url);
        CHECK(deep.is_subdomain_of(dom));
        auto sub443_url = yv::DisplaySafeUrl::parse("https://sub.example.com:443");
        auto dom443_url = yv::DisplaySafeUrl::parse("https://example.com:443");
        auto sub443 = RealmRef::from_url(sub443_url);
        auto dom443 = RealmRef::from_url(dom443_url);
        CHECK(sub443.is_subdomain_of(dom443));
    }

    // Path prefix helpers
    {
        CHECK(is_path_prefix("/simple", "/simple"));
        CHECK(is_path_prefix("/simple", "/simple/anyio"));
        CHECK(is_path_prefix("/files/", "/files//wheel.whl"));
        CHECK(!is_path_prefix("/simple", "/simpleevil"));
        CHECK(!is_path_prefix("/simple", "/simple-evil"));
        CHECK(!is_path_prefix("/simple", "/simpl"));
        // Точное соответствие uv-auth/src/index.rs::test_strip_path_prefix:
        CHECK(strip_path_prefix("/files", "/files").value() == "");
        CHECK(!strip_path_prefix("/files/", "/files").has_value());
        CHECK(strip_path_prefix("/files/", "/files//wheel.whl").value() == "/wheel.whl");
        CHECK(strip_path_prefix("/files", "/files//wheel.whl").value() == "/wheel.whl");
    }

    // Service parsing & validation
    {
        auto s = Service::from_url("https://example.com/simple");
        CHECK_EQ(s.to_string(), "https://example.com/simple");
        auto s2 = Service::from_url("example.com/simple");
        CHECK_EQ(s2.to_string(), "https://example.com/simple");
        auto s_http_local = Service::from_url("http://127.0.0.1:8080/simple");
        CHECK_EQ(s_http_local.to_string(), "http://127.0.0.1:8080/simple");

        bool threw_https = false;
        try { Service::from_url("http://example.com/simple"); }
        catch (const ServiceParseError& e) {
            threw_https = (e.kind() == ServiceParseError::Kind::HttpsRequired);
        }
        CHECK(threw_https);

        bool threw_scheme = false;
        try { Service::from_url("ftp://example.com/simple"); }
        catch (const ServiceParseError& e) {
            threw_scheme = (e.kind() == ServiceParseError::Kind::UnsupportedScheme);
        }
        CHECK(threw_scheme);
    }

    // TextCredentialStore prefix matching, specificity, ambiguity, TOML & 0600 perms
    {
        TextCredentialStore store;
        store.insert(Service::from_url("https://example.com/api"),
                     Credentials::basic("general", "pass1"));
        store.insert(Service::from_url("https://example.com/api/v1"),
                     Credentials::basic("specific", "pass2"));

        auto c1 = store.get_credentials("https://example.com/api/v1/users");
        CHECK(c1.has_value());
        CHECK_EQ(std::string(*c1->username()), "specific");

        auto c2 = store.get_credentials("https://example.com/api/v2");
        CHECK(c2.has_value());
        CHECK_EQ(std::string(*c2->username()), "general");

        // Partial segment must NOT match
        CHECK(store.get_credentials("https://example.com/apiary").has_value() == false);
        CHECK(store.get_credentials("https://example.com/ap").has_value() == false);
        CHECK(store.get_credentials("https://example.com").has_value() == false);

        // Username filtering
        auto cu = store.get_credentials("https://example.com/api/v1/users", "general");
        CHECK(cu.has_value());
        CHECK_EQ(std::string(*cu->username()), "general");
        CHECK(store.get_credentials("https://example.com/api/v1/users", "nobody").has_value() == false);

        // Ambiguous usernames on same service
        TextCredentialStore amb;
        amb.insert(Service::from_url("https://example.com/api"),
                   Credentials::basic("user1", "pass1"));
        amb.insert(Service::from_url("https://example.com/api"),
                   Credentials::basic("user2", "pass2"));
        bool threw_amb = false;
        try { amb.get_credentials("https://example.com/api/v1"); }
        catch (const LookupError&) { threw_amb = true; }
        CHECK(threw_amb);
        auto amb_u1 = amb.get_credentials("https://example.com/api/v1", "user1");
        CHECK(amb_u1.has_value());
        CHECK_EQ(std::string(*amb_u1->username()), "user1");

        // Write to disk with 0600 permissions and reload
        auto dir = make_temp_dir("auth_store");
        auto file = dir / "credentials.toml";
        store.insert(Service::from_url("https://pypi.org"),
                     Credentials::bearer("pypi-secret-token"));
        store.write(file);
#ifndef _WIN32
        struct stat st{};
        CHECK(::stat(file.c_str(), &st) == 0);
        CHECK_EQ((st.st_mode & 0777), 0600);
#endif
        auto loaded = TextCredentialStore::load(file);
        auto token_cred = loaded.get_credentials("https://pypi.org/simple/");
        CHECK(token_cred.has_value());
        CHECK(token_cred->kind() == Credentials::Kind::Bearer);
        CHECK_EQ(token_cred->token().as_string(), "pypi-secret-token");

        // remove
        loaded.remove(Service::from_url("https://pypi.org"));
        CHECK(loaded.get_credentials("https://pypi.org/simple/").has_value() == false);

        fs::remove_all(dir);
    }

    // CredentialsCache URL trie longest-prefix matching
    {
        CredentialsCache cache;
        cache.store_credentials("https://example.com/team",
                                Credentials::basic("team", "pass1"));
        cache.store_credentials("https://example.com/team/private/simple",
                                Credentials::basic("private", "pass2"));

        auto c_child = cache.get_url("https://example.com/team/private/simple/anyio",
                                     Username::none());
        CHECK(c_child.has_value());
        CHECK_EQ(std::string(*(*c_child)->username()), "private");

        auto c_parent = cache.get_url("https://example.com/team/private/files",
                                      Username::none());
        CHECK(c_parent.has_value());
        CHECK_EQ(std::string(*(*c_parent)->username()), "team");

        CHECK(cache.get_url("https://example.com/foobar", Username::none()).has_value() == false);
    }

    // AuthMiddleware multi-layer lookup + 401 retry
    {
        auto dir = make_temp_dir("auth_mw");
        auto netrc_path = dir / ".netrc";
        {
            std::ofstream f(netrc_path);
            f << "machine netrc.example.com\nlogin nuser\npassword npass\n";
        }
        auto text_path = dir / "credentials.toml";
        {
            TextCredentialStore ts;
            ts.insert(Service::from_url("https://store.example.com"),
                      Credentials::basic("suser", "spass"));
            ts.write(text_path);
        }

        // Use constructor with netrc disabled first, then explicit path
        AuthMiddleware::Config cfg;
        cfg.use_text_store = false;
        cfg.keyring = KeyringProviderType::Disabled;
        AuthMiddleware mw(cfg);

        // Set via cache -> prepare_request attaches header
        mw.set_credentials("https://cache.example.com/simple",
                           Credentials::basic("cuser", "cpass"));
        AuthRequest req;
        req.url = "https://cache.example.com/simple/anyio/";
        auto out = mw.prepare_request(req);
        CHECK(out.authenticated);
        CHECK_EQ(out.request.headers.at("Authorization"), "Basic " + base64_encode("cuser:cpass"));

        // 401 retry with explicit in-memory cached creds
        AuthRequest unauth;
        unauth.url = "https://cache.example.com/other";
        auto retry = mw.handle_auth_failure(unauth, 401);
        CHECK(retry.has_value());
        CHECK_EQ(retry->headers.at("Authorization"), "Basic " + base64_encode("cuser:cpass"));

        // Policy Never blocks auth
        Indexes idxs;
        idxs.insert("https://public.example.com", AuthPolicy::Never);
        AuthMiddleware::Config cfg_never;
        cfg_never.use_text_store = false;
        cfg_never.indexes = {Index{"https://public.example.com", "https://public.example.com", AuthPolicy::Never}};
        AuthMiddleware mw_never(cfg_never);
        mw_never.set_credentials("https://public.example.com", Credentials::basic("u", "p"));
        AuthRequest pub_req;
        pub_req.url = "https://public.example.com/simple/";
        CHECK(mw_never.prepare_request(pub_req).authenticated == false);
        CHECK(mw_never.handle_auth_failure(pub_req, 401).has_value() == false);

        // Text store + netrc lookup
        AuthMiddleware::Config cfg2;
        cfg2.netrc_path = netrc_path;
        cfg2.use_text_store = true;
        cfg2.text_store_path = text_path;
        cfg2.keyring = KeyringProviderType::Disabled;
        AuthMiddleware mw2(cfg2);
        auto c_netrc = mw2.lookup_credentials(yv::DisplaySafeUrl::parse("https://netrc.example.com/simple"));
        CHECK(c_netrc.has_value());
        CHECK_EQ(std::string(*c_netrc->username()), "nuser");
        CHECK_EQ(std::string(*c_netrc->password_str()), "npass");

        auto c_store = mw2.lookup_credentials(yv::DisplaySafeUrl::parse("https://store.example.com/pkg"));
        CHECK(c_store.has_value());
        CHECK_EQ(std::string(*c_store->username()), "suser");

        fs::remove_all(dir);
    }

    // OIDC token decoding
    {
        std::string claims = R"({"aud":"sigstore","sub":"repo:astral-sh/uv"})";
        std::string b64 = base64url_encode_no_pad(claims);
        std::string jwt = "eyJhbGciOiJFUzI1NiJ9." + b64 + ".sig";
        auto decoded = decode_oidc_token_json(jwt);
        CHECK(decoded.find("sigstore") != std::string::npos);

        bool threw_fmt = false;
        try { decode_oidc_token_json("only.two"); }
        catch (const OidcTokenError& e) { threw_fmt = (e.kind() == OidcTokenError::Kind::Format); }
        CHECK(threw_fmt);
    }
    std::cout << "  PASS: Auth" << std::endl;
}

// ============================================================================
// 5. Git types tests (uv-git-types parity)
// ============================================================================

static void test_git_types() {
    using namespace yv::git;

    // GitOid
    {
        auto oid1 = GitOid::parse("4a23745badf5bf5ef7928f1e346e9986bd696d82");
        auto oid_up = GitOid::parse("4A23745BADF5BF5EF7928F1E346E9986BD696D82");
        CHECK_EQ(oid1, oid_up);
        CHECK(oid1.is_sha1());
        CHECK(!oid1.is_sha256());
        CHECK_EQ(std::string(oid1.short_str()), "4a23745badf5bf5e");
        CHECK_EQ(std::string(oid1.as_tiny_str()), "4a23745b");

        // SHA-256 (64 hex chars)
        auto oid256 = GitOid::parse(std::string(64, 'a'));
        CHECK(oid256.is_sha256());
        CHECK(!oid256.is_sha1());

        // Errors
        auto expect_err = [](const std::string& s, OidParseErrorKind k) {
            bool threw = false;
            try { GitOid::parse(s); }
            catch (const OidParseError& e) { threw = (e.kind() == k); }
            CHECK(threw);
        };
        expect_err("", OidParseErrorKind::Empty);
        expect_err(std::string(39, 'a'), OidParseErrorKind::WrongLength);
        expect_err(std::string(41, 'a'), OidParseErrorKind::WrongLength);
        expect_err(std::string(40, 'x'), OidParseErrorKind::NotHex);
    }

    // GitReference
    {
        auto r_default = GitReference::from_rev(std::nullopt);
        CHECK(r_default.kind == GitReference::Kind::DefaultBranch);
        CHECK(r_default.as_str().has_value() == false);
        CHECK_EQ(r_default.as_rev(), "HEAD");

        auto r_named = GitReference::from_rev(std::string_view("refs/pull/493/head"));
        CHECK(r_named.kind == GitReference::Kind::NamedRef);
        CHECK_EQ(*r_named.as_str(), "refs/pull/493/head");

        auto r_commit = GitReference::from_rev(std::string_view("0dacfd662c64cb4ceb16e6cf65a157a8b715b979"));
        CHECK(r_commit.kind == GitReference::Kind::Commit);
        CHECK(r_commit.is_full_commit());
        CHECK(r_commit.as_commit().has_value());

        auto r_short = GitReference::from_rev(std::string_view("0dacfd6"));
        CHECK(r_short.kind == GitReference::Kind::BranchOrTagOrCommit);

        auto r_branch = GitReference::from_rev(std::string_view("main"));
        CHECK(r_branch.kind == GitReference::Kind::BranchOrTag);

        // URL percent-encoding matches Python quote(rev, safe="/")
        CHECK_EQ(*r_named.as_url_rev(), "refs/pull/493/head");
        auto r_special = GitReference::BranchOrTag("dev@1#2%");
        CHECK_EQ(*r_special.as_url_rev(), "dev%401%232%25");
    }

    // GitUrl parsing, .git normalization, with_precise, with_reference
    {
        // Legacy test compatibility
        auto u0 = parse_git_url("https://github.com/user/repo.git");
        CHECK_EQ(u0.repository, "https://github.com/user/repo.git");
        CHECK(!u0.reference.has_value());

        auto u1 = parse_git_url("https://github.com/user/repo.git@v1.0");
        CHECK_EQ(u1.repository, "https://github.com/user/repo.git");
        CHECK_EQ(u1.reference.value_or(""), "v1.0");

        auto u2 = parse_git_url("git+https://github.com/user/repo.git");
        CHECK_EQ(u2.repository, "https://github.com/user/repo.git");

        // Percent-encoded reference
        auto u3 = GitUrl::parse_or_throw("https://example.com/pkg.git@dev%401%232");
        CHECK_EQ(u3.url().to_raw_string(), "https://example.com/pkg.git");
        CHECK_EQ(*u3.git_reference().as_str(), "dev@1#2");

        // SCP-like SSH syntax
        auto u4 = GitUrl::parse_or_throw("git@github.com:org/repo.git@main");
        CHECK_EQ(u4.url().scheme(), "ssh");
        CHECK_EQ(u4.url().host(), "github.com");
        CHECK_EQ(u4.url().path(), "/org/repo.git");
        CHECK_EQ(*u4.git_reference().as_str(), "main");

        // Subdirectory fragment
        auto u5 = GitUrl::parse_or_throw("git+https://github.com/pypa/repo.git@v1.0#subdirectory=pkg_resources/pkg_a");
        CHECK_EQ(u5.url().to_raw_string(), "https://github.com/pypa/repo.git");
        CHECK_EQ(*u5.git_reference().as_str(), "v1.0");
        CHECK_EQ(*u5.subdirectory, "pkg_resources/pkg_a");

        // Ambiguous revision rejected
        auto bad = GitUrl::parse("https://example.com/pkg.git@dev@1.2.3");
        CHECK(std::holds_alternative<GitUrlParseError>(bad));

        // Full commit & with_precise mismatch check
        std::string rev1 = "0dacfd662c64cb4ceb16e6cf65a157a8b715b979";
        std::string rev2 = "b270df1a2fb5d012294e9aaf05e7e0bab1e6a389";
        auto oid1 = GitOid::parse(rev1);
        auto oid2 = GitOid::parse(rev2);
        auto u_commit = GitUrl::parse_or_throw("https://example.com/pkg.git@" + rev1);
        CHECK(u_commit.git_reference().kind == GitReference::Kind::Commit);
        CHECK_EQ(*u_commit.precise(), oid1);
        auto mismatched = u_commit.with_precise(oid2);
        CHECK(std::holds_alternative<GitUrlParseError>(mismatched));

        // with_reference clears precise commit
        auto u_branch = GitUrl::parse_or_throw("https://example.com/pkg.git");
        auto u_with_c = std::get<GitUrl>(u_branch.with_precise(oid1));
        CHECK_EQ(*u_with_c.precise(), oid1);
        auto u_new_ref = u_with_c.with_reference(GitReference::Branch("main"));
        CHECK(!u_new_ref.precise().has_value());

        // canonical_url & cache_key stability
        auto c1 = GitUrl::parse_or_throw("https://github.com/PYPA/MyRepo.git@main");
        auto c2 = GitUrl::parse_or_throw("https://github.com/pypa/myrepo@main");
        CHECK_EQ(c1.canonical_url(), c2.canonical_url());
        CHECK_EQ(c1.cache_key(), c2.cache_key());
    }

    // GitHubRepository
    {
        auto url = yv::DisplaySafeUrl::parse("https://github.com/astral-sh/uv.git");
        auto gh = GitHubRepository::parse(url);
        CHECK(gh.has_value());
        CHECK_EQ(gh->owner, "astral-sh");
        CHECK_EQ(gh->repo, "uv");

        auto bad_host = yv::DisplaySafeUrl::parse("https://gitlab.com/astral-sh/uv");
        CHECK(GitHubRepository::parse(bad_host).has_value() == false);
        auto bad_path = yv::DisplaySafeUrl::parse("https://github.com/astral-sh/uv/extra");
        CHECK(GitHubRepository::parse(bad_path).has_value() == false);
    }

    // GitLfs
    {
        CHECK(to_string(GitLfs::Enabled) == "enabled");
        CHECK(to_string(GitLfs::Disabled) == "disabled");
        ::setenv("UV_GIT_LFS", "true", 1);
        CHECK(git_lfs_from_env() == GitLfs::Enabled);
        ::setenv("UV_GIT_LFS", "0", 1);
        CHECK(git_lfs_from_env() == GitLfs::Disabled);
        ::unsetenv("UV_GIT_LFS");
    }
    std::cout << "  PASS: Git types" << std::endl;
}

// ============================================================================
// 6. Sigstore tests (uv-sigstore + PEP 740 parity)
// ============================================================================

static std::pair<std::string, std::string> generate_ec_p256_pem_keypair() {
    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr);
    CHECK(ctx != nullptr);
    CHECK(EVP_PKEY_keygen_init(ctx) == 1);
    CHECK(EVP_PKEY_CTX_set_ec_paramgen_curve_nid(ctx, NID_X9_62_prime256v1) == 1);
    EVP_PKEY* pkey = nullptr;
    CHECK(EVP_PKEY_keygen(ctx, &pkey) == 1);
    EVP_PKEY_CTX_free(ctx);

    auto to_pem = [&](bool priv) -> std::string {
        BIO* bio = BIO_new(BIO_s_mem());
        if (priv) {
            CHECK(PEM_write_bio_PrivateKey(bio, pkey, nullptr, nullptr, 0, nullptr, nullptr) == 1);
        } else {
            CHECK(PEM_write_bio_PUBKEY(bio, pkey) == 1);
        }
        char* data = nullptr;
        long len = BIO_get_mem_data(bio, &data);
        std::string out(data, static_cast<std::size_t>(len));
        BIO_free(bio);
        return out;
    };

    std::string priv = to_pem(true);
    std::string pub = to_pem(false);
    EVP_PKEY_free(pkey);
    return {priv, pub};
}

static void test_sigstore() {
    using namespace yv::sigstore;

    // SHA-256 known vector ("abc")
    {
        auto digest = sha256_hex("abc");
        CHECK_EQ(digest, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        auto bytes = sha256_bytes("abc");
        CHECK_EQ(hex_encode(bytes.data(), bytes.size()), digest);
    }

    // DSSE PAE exact format (parity with uv-sigstore/src/dsse.rs)
    {
        std::string stmt = R"({"_type":"https://in-toto.io/Statement/v1"})";
        std::string pae = create_dsse_pae(DSSE_PAYLOAD_TYPE, stmt);
        std::string expected = "DSSEv1 28 application/vnd.in-toto+json " +
                               std::to_string(stmt.size()) + " " + stmt;
        CHECK_EQ(pae, expected);
    }

    // Publish statement builder (parity with uv-publish/src/attestations.rs)
    {
        auto stmt_str = build_publish_statement(
            "Example_Pkg-1.0-py3-none-any.whl",
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        auto j = nlohmann::json::parse(stmt_str);
        CHECK_EQ(j["_type"].get<std::string>(), "https://in-toto.io/Statement/v1");
        CHECK_EQ(j["predicateType"].get<std::string>(), "https://docs.pypi.org/attestations/publish/v1");
        CHECK_EQ(j["subject"][0]["name"].get<std::string>(), "Example_Pkg-1.0-py3-none-any.whl");
        CHECK_EQ(j["subject"][0]["digest"]["sha256"].get<std::string>(),
                 "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        CHECK(j["predicate"].is_object() && j["predicate"].empty());
    }

    // OpenSSL ECDSA P-256 DSSE envelope sign & verify roundtrip
    {
        auto [priv_pem, pub_pem] = generate_ec_p256_pem_keypair();
        std::string stmt_str = build_publish_statement(
            "demo-0.1.0-py3-none-any.whl",
            sha256_hex("hello world"));
        auto env = create_dsse_envelope(priv_pem, stmt_str);
        CHECK_EQ(env.payload_type, std::string(DSSE_PAYLOAD_TYPE));
        CHECK_EQ(env.signatures.size(), 1u);
        auto decoded = decode_envelope_payload(env);
        CHECK(decoded.has_value());
        CHECK_EQ(*decoded, stmt_str);
        CHECK(verify_dsse_envelope(pub_pem, env, DSSE_PAYLOAD_TYPE));

        // Tampered payload fails verification
        Envelope tampered = env;
        tampered.payload = yv::auth::base64_encode("tampered");
        CHECK(!verify_dsse_envelope(pub_pem, tampered));
    }

    // Rekor v1 conversion (matching upstream test vector in uv-sigstore/src/lib.rs)
    {
        auto repeat_hex = [](const char* pair) {
            std::string s;
            s.reserve(64);
            for (int i = 0; i < 32; ++i) s += pair;
            return s;
        };
        std::string hex12 = repeat_hex("12"), hex34 = repeat_hex("34"), hexab = repeat_hex("ab");
        nlohmann::json entry = {
            {"body", yv::auth::base64_encode("{}")},
            {"integratedTime", 1700000000},
            {"logID", hex12},
            {"logIndex", 10},
            {"verification", {
                {"signedEntryTimestamp", "c2ln"},
                {"inclusionProof", {
                    {"rootHash", hex34},
                    {"logIndex", 0},
                    {"treeSize", 2},
                    {"hashes", nlohmann::json::array({hexab})},
                    {"checkpoint", "test checkpoint\n"},
                }},
            }},
        };
        nlohmann::json resp = {{"abcd", entry}};
        std::string err;
        auto tle = parse_rekor_v1_entries(resp, &err);
        CHECK(tle.has_value());
        CHECK_EQ(tle->log_index, "10");
        CHECK_EQ(tle->integrated_time, "1700000000");
        CHECK_EQ(tle->log_id_key_id, yv::auth::base64_encode(std::string(32, '\x12')));
        CHECK_EQ(tle->inclusion_proof.root_hash, yv::auth::base64_encode(std::string(32, '\x34')));
        CHECK_EQ(tle->inclusion_proof.hashes.size(), 1u);
        CHECK_EQ(tle->inclusion_proof.hashes[0], yv::auth::base64_encode(std::string(32, '\xab')));
    }

    // PEP 740 Attestation & Bundle JSON round-trip
    {
        Attestation att;
        att.version = 1;
        att.verification_material.certificate = "Y2VydA==";
        TransparencyLogEntry tle;
        tle.log_index = "10";
        tle.log_id_key_id = "MTIz";
        tle.integrated_time = "1700000000";
        tle.signed_entry_timestamp = "c2ln";
        tle.inclusion_proof.log_index = "0";
        tle.inclusion_proof.tree_size = "2";
        tle.inclusion_proof.root_hash = "MTIz";
        tle.inclusion_proof.checkpoint_envelope = "cp\n";
        tle.canonicalized_body = "Ym9keQ==";
        att.verification_material.transparency_entries.push_back(tle);
        att.envelope.payload = yv::auth::base64_encode("statement");
        att.envelope.payload_type = std::string(DSSE_PAYLOAD_TYPE);
        att.envelope.signatures.push_back(Signature{"c2ln"});

        std::string json_str = att.to_json_string();
        auto parsed = Attestation::parse(json_str);
        CHECK_EQ(parsed.version, 1);
        CHECK_EQ(parsed.verification_material.certificate, "Y2VydA==");
        CHECK_EQ(parsed.verification_material.transparency_entries.size(), 1u);
        CHECK_EQ(parsed.verification_material.transparency_entries[0].log_index, "10");
        CHECK_EQ(parsed.envelope.payload, yv::auth::base64_encode("statement"));
        CHECK_EQ(parsed.envelope.signatures[0].sig, "c2ln");

        Bundle bundle;
        bundle.attestations.push_back(att);
        auto b2 = Bundle::parse(bundle.to_json_string());
        CHECK_EQ(b2.attestations.size(), 1u);
        CHECK_EQ(b2.attestations[0].envelope.signatures[0].sig, "c2ln");
    }

    // HttpStatusError bearer token redaction
    {
        auto err = make_http_status_error("Fulcio", 403, "Forbidden",
                                          "issuer rejected token-secret", "token-secret");
        CHECK_EQ(err.to_string(), "Fulcio returned HTTP 403 Forbidden: issuer rejected [REDACTED]");
    }

    // SigstoreToken audience check & Publisher mapping
    {
        std::string good_claims = yv::auth::base64url_encode_no_pad(R"({"aud":"sigstore"})");
        auto tok = SigstoreToken::parse("header." + good_claims + ".sig");
        CHECK_EQ(tok.value(), "header." + good_claims + ".sig");

        std::string bad_claims = yv::auth::base64url_encode_no_pad(R"({"aud":"other"})");
        bool threw = false;
        try { SigstoreToken::parse("header." + bad_claims + ".sig"); }
        catch (const SigningError& e) {
            threw = (e.kind() == SigningError::Kind::TokenAudience);
        }
        CHECK(threw);

        CHECK(publisher_from_issuer("https://token.actions.githubusercontent.com") == Publisher::GitHub);
        CHECK(publisher_from_issuer("https://gitlab.com") == Publisher::GitLab);
        CHECK(publisher_from_issuer("https://accounts.google.com") == Publisher::Google);
        CHECK(publisher_from_issuer("https://platform.activestate.com") == Publisher::ActiveState);
        CHECK(!publisher_from_issuer("https://unknown.example.com").has_value());
        CHECK_EQ(publisher_name(Publisher::GitHub), "GitHub");
    }
    std::cout << "  PASS: Sigstore" << std::endl;
}

int main() {
    std::cout << "=== Auth, URL, Netrc, Keyring, Git Types & Sigstore Tests ===" << std::endl;
    test_display_safe_url();
    test_netrc();
    test_keyring();
    test_auth();
    test_git_types();
    test_sigstore();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
